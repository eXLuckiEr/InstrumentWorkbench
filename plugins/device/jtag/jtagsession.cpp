#include "jtagsession.h"

#include <map>

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>

#include "jtagsettings.h"

namespace {
const QString kRole = QStringLiteral("cable");
constexpr int kMaxDiagLines = 12;

QString hex8(uint32_t v) { return QStringLiteral("0x") + QString::number(v, 16).rightJustified(8, QLatin1Char('0')).toUpper(); }
}

bool CableAdapter::shift(const jtag::Bits &tms, const jtag::Bits &tdi, jtag::Bits &tdo, std::string *error)
{
    QString e;
    if (m_cable && m_cable->shift(tms, tdi, tdo, &e))
        return true;
    if (error)
        *error = e.isEmpty() ? std::string("the JTAG cable is not available") : e.toStdString();
    return false;
}

JtagSession::JtagSession(const Endpoints &endpoints, iwp::DeviceModel *model, QObject *parent)
    : SessionBase(endpoints, model, parent), m_timer(new QTimer(this))
{
    m_cable = qobject_cast<iwp::JtagEndpoint *>(endpoint(kRole));
    connect(m_timer, &QTimer::timeout, this, &JtagSession::poll);
}

void JtagSession::note(const QString &line)
{
    if (m_diag.size() < kMaxDiagLines)
        m_diag.append(line);
}

void JtagSession::resetModel()
{
    if (m_ctl)
        controlRelease();
    m_timer->stop();
    m_ctl = false;
    m_ctlDev = -1;
    m_planToken = -1;
    m_pinMap.clear();
    m_pinBase.clear();
    m_nets.clear();
    m_usable = false;
    m_failures = 0;
    m_devs.clear();
    m_defs.clear();
    m_diag.clear();
    m_chain.reset();
    m_adapter.reset();
    model()->update(QStringLiteral("devices"), QVariantList(), kRole);
    model()->update(QStringLiteral("pins"), QVariantList(), kRole);
    model()->update(QStringLiteral("balls"), QVariantList(), kRole);
    model()->update(QStringLiteral("values"), QByteArray(), kRole);
    model()->update(QStringLiteral("diag"), QString(), kRole);
    model()->update(QStringLiteral("nets_info"), QString(), kRole);
    publishControl();
}

void JtagSession::onStart()
{
    if (!m_cable) {
        fail(tr("No JTAG cable is connected to this device"));
        return;
    }
    resetModel();
    QString error;
    if (!connectChain(&error)) {
        fail(error);
        return;
    }
    setRunning();
}

void JtagSession::onStopped()
{
    m_timer->stop();
    if (m_ctl)
        controlRelease();   // the pins go back to the logic of the device, as far as the cable still works
}

void JtagSession::onCommand(const QString &name, const QVariant &arg)
{
    if (!m_cable)
        return;
    if (name == QLatin1String("reload")) {
        resetModel();
        QString error;
        if (!connectChain(&error))
            model()->postEvent(QStringLiteral("log"), error);
    } else if (name == QLatin1String("control_enter")) {
        controlEnter(arg.toInt());
    } else if (name == QLatin1String("control_plan")) {
        controlPlan(arg.toMap());
    } else if (name == QLatin1String("control_apply")) {
        controlApply(arg.toInt());
    } else if (name == QLatin1String("control_release")) {
        controlRelease();
    }
}

void JtagSession::publishControl(const QString &error)
{
    QVariantMap c;
    c["active"] = m_ctl;
    c["dev"] = m_ctlDev;
    c["name"] = m_ctl && m_ctlDev >= 0 && m_devs[size_t(m_ctlDev)].bsdl ? QString::fromStdString(m_devs[size_t(m_ctlDev)].bsdl->entity) : QString();
    c["error"] = error;
    model()->update(QStringLiteral("control"), c, kRole);
    if (!m_ctl)
        model()->update(QStringLiteral("control_plan"), QVariantMap(), kRole);
}

// EXTEST on for one device. The image is a fresh SAMPLE of that device, so every pin keeps the state it has now
// (driven pins keep their level, the others stay inputs); nothing changes until a plan is applied. The logic of the
// device is cut off from its pins as long as this lasts.
void JtagSession::controlEnter(int dev)
{
    if (m_ctl || !m_chain || !m_usable)
        return;
    if (dev < 0 || size_t(dev) >= m_devs.size() || !m_devs[size_t(dev)].sampleable() || m_defs[size_t(dev)].empty()) {
        publishControl(tr("That device has no pins that can be driven."));
        return;
    }
    if (!m_devs[size_t(dev)].bsdl->hasInstruction("EXTEST")) {
        publishControl(tr("The BSDL file of that device has no EXTEST instruction."));
        return;
    }
    m_timer->stop();
    std::vector<jtag::Bits> cells;
    std::string err;
    if (!m_chain->sample(m_devs, cells, err) || cells[size_t(dev)].empty()) {
        publishControl(QString::fromStdString(err.empty() ? std::string("the pins could not be read") : err));
        m_timer->start(JtagSettings::load().periodMs);
        return;
    }
    const jtag::Bits image = cells[size_t(dev)];
    if (!m_chain->extestEnter(m_devs, size_t(dev), image, cells, err)) {
        std::string ignore;
        m_chain->extestLeave(ignore);   // whatever was done, give the pins back
        publishControl(QString::fromStdString(err));
        m_timer->start(JtagSettings::load().periodMs);
        return;
    }
    m_ctl = true;
    m_ctlDev = dev;
    m_image = image;
    m_planToken = -1;
    note(tr("Control mode is ON for device %1: its logic is cut off from the pins.").arg(dev));
    model()->update(QStringLiteral("diag"), m_diag.join(QLatin1Char('\n')), kRole);
    publishControl();
    m_timer->start(JtagSettings::load().periodMs);
    poll();
}

// What would change if the wishes were applied. Nothing is sent to the chain here; the answer lists every pin that
// would behave differently, also those that only share a control cell with a pin that was asked for.
void JtagSession::controlPlan(const QVariantMap &arg)
{
    const int token = arg.value(QStringLiteral("token")).toInt();
    QVariantMap answer;
    answer["token"] = token;
    answer["ok"] = false;
    m_planToken = -1;
    if (!m_ctl) {
        answer["error"] = tr("The control mode is off.");
        model()->update(QStringLiteral("control_plan"), answer, kRole);
        return;
    }
    jtag::Bits image = m_image;
    const std::vector<jtag::PinDef> &defs = m_defs[size_t(m_ctlDev)];
    std::vector<bool> asked(defs.size(), false);
    for (const QVariant &v : arg.value(QStringLiteral("changes")).toList()) {
        const QVariantMap c = v.toMap();
        const int pin = c.value(QStringLiteral("pin")).toInt();
        const int mode = c.value(QStringLiteral("mode")).toInt();
        if (pin < 0 || size_t(pin) >= m_pinMap.size() || m_pinMap[size_t(pin)].first != m_ctlDev || mode < 1 || mode > 3)
            continue;
        const size_t local = size_t(m_pinMap[size_t(pin)].second);
        std::string err;
        const jtag::PinMode m = mode == 1 ? jtag::PinMode::Drive0 : (mode == 2 ? jtag::PinMode::Drive1 : jtag::PinMode::HiZ);
        if (!jtag::applyMode(defs[local], m, image, err)) {
            answer["error"] = QString::fromStdString(err);
            model()->update(QStringLiteral("control_plan"), answer, kRole);
            return;
        }
        asked[local] = true;
    }
    QVariantList items;
    for (const jtag::PlanItem &it : jtag::planChanges(defs, m_image, image)) {
        QVariantMap e;
        e["pin"] = m_pinBase[size_t(m_ctlDev)] + int(it.pin);
        e["ball"] = QString::fromStdString(defs[it.pin].ball);
        e["port"] = QString::fromStdString(defs[it.pin].port) + (defs[it.pin].index >= 0 ? QStringLiteral("(%1)").arg(defs[it.pin].index) : QString());
        e["before"] = QString::fromStdString(it.before);
        e["after"] = QString::fromStdString(it.after);
        e["requested"] = bool(asked[it.pin]);
        items.append(e);
    }
    answer["items"] = items;
    answer["ok"] = true;
    if (items.isEmpty())
        answer["error"] = tr("Nothing would change.");
    else {
        m_planToken = token;
        m_planImage = image;
    }
    model()->update(QStringLiteral("control_plan"), answer, kRole);
}

// Applies exactly the plan that the user was shown: the image of that plan, not a new one.
void JtagSession::controlApply(int token)
{
    if (!m_ctl || token != m_planToken || m_planImage.size() != m_image.size()) {
        model()->postEvent(QStringLiteral("log"), tr("The plan is out of date, nothing was changed."));
        return;
    }
    m_image = m_planImage;
    m_planToken = -1;
    model()->update(QStringLiteral("control_plan"), QVariantMap(), kRole);
    poll();   // shifts the new image in
}

void JtagSession::controlRelease(const QString &why)
{
    const bool was = m_ctl;
    m_ctl = false;
    m_ctlDev = -1;
    m_planToken = -1;
    if (m_chain) {
        std::string err;
        m_chain->extestLeave(err);   // TMS high five times
        if (!err.empty())
            note(tr("Leaving the control mode: %1").arg(QString::fromStdString(err)));
    }
    if (was) {
        note(why.isEmpty() ? tr("Control mode is OFF: the pins are back with the logic of the device.") : why);
        model()->update(QStringLiteral("diag"), m_diag.join(QLatin1Char('\n')), kRole);
    }
    publishControl(why);
    if (was && m_usable && !m_timer->isActive())
        m_timer->start(JtagSettings::load().periodMs);
}

void JtagSession::loadLibrary(const QString &dirPath)
{
    m_lib = jtag::BsdlLibrary();
    const QDir dir(dirPath);
    if (!dir.exists()) {
        note(tr("The BSDL folder %1 does not exist. Create it and put the *.bsdl files of your devices there, or choose another folder in the settings.").arg(dirPath));
        model()->update(QStringLiteral("bsdl_info"), tr("no folder: %1").arg(dirPath), kRole);
        return;
    }
    int loaded = 0;
    QDirIterator it(dir.absolutePath(), {QStringLiteral("*.bsdl"), QStringLiteral("*.BSDL"), QStringLiteral("*.bsd"), QStringLiteral("*.BSD")},
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        std::string err;
        if (m_lib.add(f.readAll().toStdString(), QFileInfo(path).fileName().toStdString(), err))
            ++loaded;
        else
            note(tr("%1: not usable (%2)").arg(QFileInfo(path).fileName(), QString::fromStdString(err)));
    }
    model()->update(QStringLiteral("bsdl_info"), tr("%1 BSDL files in %2").arg(loaded).arg(dirPath), kRole);
}

// The files that name the nets of the board, one set per device of the chain (the user assigns them on the page).
// A file may be of any of the three kinds; the kind comes from its extension. Several files of a device are merged.
void JtagSession::loadNets(const QMap<QString, QStringList> &files)
{
    m_nets.assign(m_devs.size(), std::map<std::string, std::string>());
    int count = 0, used = 0;
    for (size_t i = 0; i < m_devs.size(); ++i) {
        if (!m_devs[i].hasId)
            continue;
        for (const QString &path : files.value(JtagSettings::netKey(int(i), m_devs[i].idcode))) {
            if (path.trimmed().isEmpty())
                continue;
            const jtag::NetFormat fmt = jtag::netFormatOf(path.toStdString());
            const QString name = QFileInfo(path).fileName();
            if (fmt == jtag::NetFormat::Unknown) {
                note(tr("Device %1, %2: the net names are read from .xdc, .qsf and .lpf files only").arg(i).arg(name));
                continue;
            }
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) {
                note(tr("Device %1: %2 cannot be opened").arg(i).arg(path));
                continue;
            }
            const std::map<std::string, std::string> found = jtag::parseNets(f.readAll().toStdString(), fmt);
            if (found.empty()) {
                note(tr("Device %1, %2: no pin assignments found").arg(i).arg(name));
                continue;
            }
            ++used;
            for (const auto &kv : found)
                if (m_nets[i].emplace(kv.first, kv.second).second)
                    ++count;
        }
    }
    model()->update(QStringLiteral("nets_info"), used == 0 ? QString() : tr("%1 net names from %2 file(s)").arg(count).arg(used), kRole);
}

QString JtagSession::netOf(size_t device, const std::string &ball) const
{
    if (device >= m_nets.size() || ball.empty())
        return QString();
    const auto it = m_nets[device].find(jtag::netdetail::upper(ball));
    return it == m_nets[device].end() ? QString() : QString::fromStdString(it->second);
}

// Detects the chain, finds the files, checks the lengths, publishes what there is. False only when the chain
// cannot be reached at all (no cable, no power, TDO stuck); everything else is shown to the user and the session runs.
bool JtagSession::connectChain(QString *error)
{
    const JtagSettings settings = JtagSettings::load();
    loadLibrary(settings.effectiveDir());

    m_adapter = std::make_unique<CableAdapter>(m_cable);
    m_chain = std::make_unique<jtag::Chain>(*m_adapter);
    model()->update(QStringLiteral("cable"), m_cable->cableInfo(), kRole);

    jtag::Detected det;
    std::string err;
    if (!m_chain->detect(det, err)) {
        if (error)
            *error = QString::fromStdString(err);
        return false;
    }

    m_devs.clear();
    for (size_t i = 0; i < det.size(); ++i) {
        jtag::ChainDevice d;
        d.hasId = det.hasId[i];
        d.idcode = det.id[i];
        if (d.hasId) {
            const std::vector<jtag::BsdlLibrary::Entry> fits = m_lib.candidates(d.idcode);
            const jtag::BsdlLibrary::Entry e = m_lib.find(d.idcode);
            d.bsdl = e.device;
            d.source = e.source;
            if (fits.size() > 1)
                note(tr("IDCODE %1 fits %2 files, %3 is used").arg(hex8(d.idcode)).arg(fits.size()).arg(QString::fromStdString(e.source)));
            if (!d.bsdl)
                note(tr("Device %1 (IDCODE %2): no BSDL file in the folder. Put the file of this device there and press Rescan.")
                         .arg(i).arg(hex8(d.idcode)));
        }
        m_devs.push_back(d);
    }

    // the instruction registers: the real length of the chain against the files
    int total = 0;
    std::string irErr;
    bool lengthsKnown = m_chain->measureIr(total, irErr);
    if (!lengthsKnown)
        note(tr("The instruction register of the chain cannot be measured: %1").arg(QString::fromStdString(irErr)));
    int known = 0, unknown = 0;
    size_t unknownIndex = 0;
    for (size_t i = 0; i < m_devs.size(); ++i) {
        if (m_devs[i].irLength() > 0)
            known += m_devs[i].irLength();
        else {
            ++unknown;
            unknownIndex = i;
        }
    }
    if (lengthsKnown && unknown == 1) {
        const int rest = total - known;   // the only device without a file takes what is left
        if (rest > 0 && rest <= 64)
            m_devs[unknownIndex].manualIr = rest;
    }
    m_usable = lengthsKnown;
    for (const jtag::ChainDevice &d : m_devs)
        if (d.irLength() <= 0)
            m_usable = false;
    if (m_usable) {
        std::string checkErr;
        if (!m_chain->checkIrCapture(m_devs, checkErr)) {
            m_usable = false;
            note(QString::fromStdString(checkErr));
        }
    } else if (lengthsKnown) {
        note(tr("The files do not describe every device of the chain, the pins cannot be read (the chain has %1 bits of instruction registers).").arg(total));
    }

    loadNets(settings.netFiles);

    // what is shown
    QVariantList devices;
    QVariantList pins;
    m_pinMap.clear();
    m_pinBase.assign(m_devs.size(), 0);
    QVariantList balls;   // every ball of every package in the chain (power, ground too), for the picture of the package
    m_defs.assign(m_devs.size(), std::vector<jtag::PinDef>());
    int pinCount = 0;
    for (size_t i = 0; i < m_devs.size(); ++i) {
        const jtag::ChainDevice &d = m_devs[i];
        QVariantMap e;
        e["index"] = int(i);
        e["idcode"] = d.hasId ? hex8(d.idcode) : QString();
        const jtag::IdcodeParts parts = jtag::splitIdcode(d.idcode);
        e["maker"] = d.hasId ? QString::fromLatin1(jtag::manufacturerName(parts.manufacturer)) : QString();
        e["part"] = d.hasId ? QStringLiteral("0x%1").arg(parts.part, 4, 16, QLatin1Char('0')) : QString();
        e["name"] = d.bsdl ? QString::fromStdString(d.bsdl->entity) : QString();
        e["file"] = QString::fromStdString(d.source);
        e["netKey"] = JtagSettings::netKey(int(i), d.idcode);
        e["package"] = d.bsdl ? QString::fromStdString(d.bsdl->package) : QString();
        e["irLength"] = d.irLength();
        e["cells"] = d.sampleable() ? d.bsdl->boundaryLength : 0;
        QString state = QStringLiteral("ok");
        if (!d.hasId)
            state = QStringLiteral("bypass");
        else if (!d.bsdl)
            state = QStringLiteral("nofile");
        else if (!d.sampleable())
            state = QStringLiteral("nopins");
        e["state"] = state;
        devices.append(e);

        std::map<std::string, int> pinOfBall;   // ball -> its number in the list of pins that are read
        if (m_usable && d.sampleable()) {
            m_defs[i] = jtag::buildPinDefs(*d.bsdl);
            m_pinBase[i] = pinCount;
            int local = 0;
            for (const jtag::PinDef &p : m_defs[i]) {
                pinOfBall.emplace(p.ball, pinCount);
                m_pinMap.push_back({int(i), local++});
                QVariantMap pm;
                pm["drive"] = p.canDrive();
                pm["dev"] = int(i);
                pm["port"] = QString::fromStdString(p.port);
                pm["index"] = p.index;
                pm["ball"] = QString::fromStdString(p.ball);
                pm["net"] = netOf(i, p.ball);
                pins.append(pm);
                ++pinCount;
            }
        }
        if (d.bsdl) {
            for (const auto &entry : d.bsdl->pins) {
                const jtag::Port &port = d.bsdl->ports.count(entry.first) ? d.bsdl->ports.at(entry.first) : jtag::Port();
                for (size_t k = 0; k < entry.second.size(); ++k) {
                    const bool vec = port.vector && entry.second.size() > 1;
                    QVariantMap b;
                    b["dev"] = int(i);
                    b["ball"] = QString::fromStdString(entry.second[k]);
                    b["port"] = QString::fromStdString(entry.first);
                    b["index"] = vec ? (port.left <= port.right ? port.left + int(k) : port.left - int(k)) : -1;
                    const auto it = pinOfBall.find(entry.second[k]);
                    b["pin"] = it == pinOfBall.end() ? -1 : it->second;
                    b["mode"] = QString::fromStdString(port.mode);
                    b["net"] = netOf(i, entry.second[k]);
                    balls.append(b);
                }
            }
        }
    }
    if (m_usable && pinCount == 0)
        note(tr("None of the devices has a boundary register in its BSDL file."));

    model()->update(QStringLiteral("devices"), devices, kRole);
    model()->update(QStringLiteral("pins"), pins, kRole);
    model()->update(QStringLiteral("balls"), balls, kRole);
    model()->update(QStringLiteral("diag"), m_diag.join(QLatin1Char('\n')), kRole);

    if (m_usable && pinCount > 0) {
        m_timer->start(settings.periodMs);
        poll();   // the first picture at once
    }
    return true;
}

void JtagSession::poll()
{
    if (!m_chain || !m_usable)
        return;
    QElapsedTimer clock;
    clock.start();
    std::vector<jtag::Bits> cells;
    std::string err;
    if (m_ctl) {
        // EXTEST is on: shift the held image in again (that keeps the pins), read the inputs from what comes out.
        // What the output cells capture is the logic of the device, not the pin: show what is driven instead.
        if (!m_chain->extestScan(m_devs, m_image, cells, err)) {
            controlRelease(tr("The control mode ended: %1. The pins were released if the cable still answered; "
                              "if not, the device stays in EXTEST until it is reset or powered off.")
                               .arg(QString::fromStdString(err)));
            return;
        }
        jtag::Bits &mine = cells[size_t(m_ctlDev)];
        for (const jtag::PinDef &p : m_defs[size_t(m_ctlDev)]) {
            const jtag::PinState st = jtag::readPin(p, m_image);
            auto copy = [&](int c) {
                if (c >= 0 && size_t(c) < mine.size() && size_t(c) < m_image.size())
                    mine[size_t(c)] = m_image[size_t(c)];
            };
            copy(p.cellCtl);
            copy(p.cellOut);
            if (p.cellOut < 0 && st.driving)
                copy(p.cellBidir);
        }
    } else if (!m_chain->sample(m_devs, cells, err)) {
        if (++m_failures >= 3) {
            m_timer->stop();
            fail(QString::fromStdString(err));
        }
        return;
    }
    m_failures = 0;
    QByteArray values;
    for (size_t i = 0; i < m_devs.size(); ++i) {
        if (m_defs[i].empty())
            continue;
        for (const jtag::PinDef &p : m_defs[i]) {
            const jtag::PinState s = jtag::readPin(p, cells[i]);
            char v = s.level < 0 ? 2 : char(s.level);
            if (s.driving)
                v = char(v | 4);
            values.append(v);
        }
    }
    model()->update(QStringLiteral("values"), values, kRole);
    model()->update(QStringLiteral("scan_ms"), double(clock.nsecsElapsed()) / 1.0e6, kRole);
}
