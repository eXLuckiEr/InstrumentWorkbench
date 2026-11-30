#include "jtagsession.h"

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
    m_timer->stop();
    m_usable = false;
    m_failures = 0;
    m_devs.clear();
    m_defs.clear();
    m_diag.clear();
    m_chain.reset();
    m_adapter.reset();
    model()->update(QStringLiteral("devices"), QVariantList(), kRole);
    model()->update(QStringLiteral("pins"), QVariantList(), kRole);
    model()->update(QStringLiteral("values"), QByteArray(), kRole);
    model()->update(QStringLiteral("diag"), QString(), kRole);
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
}

void JtagSession::onCommand(const QString &name, const QVariant &)
{
    if (name != QLatin1String("reload") || !m_cable)
        return;
    resetModel();
    QString error;
    if (!connectChain(&error))
        model()->postEvent(QStringLiteral("log"), error);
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

    // what is shown
    QVariantList devices;
    QVariantList pins;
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

        if (m_usable && d.sampleable()) {
            m_defs[i] = jtag::buildPinDefs(*d.bsdl);
            for (const jtag::PinDef &p : m_defs[i]) {
                QVariantMap pm;
                pm["dev"] = int(i);
                pm["port"] = QString::fromStdString(p.port);
                pm["index"] = p.index;
                pm["ball"] = QString::fromStdString(p.ball);
                pins.append(pm);
                ++pinCount;
            }
        }
    }
    if (m_usable && pinCount == 0)
        note(tr("None of the devices has a boundary register in its BSDL file."));

    model()->update(QStringLiteral("devices"), devices, kRole);
    model()->update(QStringLiteral("pins"), pins, kRole);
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
    if (!m_chain->sample(m_devs, cells, err)) {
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
