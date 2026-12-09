#include "modbussession.h"

#include <QDateTime>
#include <QElapsedTimer>

using namespace modbusmap;
namespace mb = iwp::modbus;

static const QString kBus = QStringLiteral("bus");

static mb::Bytes toBytes(const QByteArray &a)
{
    return mb::Bytes(reinterpret_cast<const uint8_t *>(a.constData()), reinterpret_cast<const uint8_t *>(a.constData()) + a.size());
}

static QByteArray toArray(const mb::Bytes &b) { return QByteArray(reinterpret_cast<const char *>(b.data()), qsizetype(b.size())); }

ModbusSession::ModbusSession(const Endpoints &endpoints, iwp::DeviceModel *model, QObject *parent)
    : SessionBase(endpoints, model, parent)
{
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &ModbusSession::cycle);
}

void ModbusSession::onStart()
{
    m_errors = 0;
    m_lastProblem.clear();
    setMode(0);   // every connection starts read-only
    reload();
    model()->update("errors", 0, kBus);
    setRunning();
}

void ModbusSession::onStopped()
{
    m_timer->stop();
    ++m_generation;
    m_busy = false;
}

void ModbusSession::reload()
{
    m_settings = ModbusSettings::load();
    ++m_generation;   // a cycle in progress belongs to the old map
    m_busy = false;
    m_plans = planReads(m_settings.registers, m_settings.maxGap, m_settings.maxRegisters);
    m_timer->start(m_settings.periodMs);
    log(tr("Register map: %n register(s), %1 request(s) per cycle, unit %2, every %3 ms", nullptr, int(m_settings.registers.size()))
            .arg(m_plans.size())
            .arg(m_settings.unit)
            .arg(m_settings.periodMs));
    QMetaObject::invokeMethod(this, &ModbusSession::cycle, Qt::QueuedConnection);
}

void ModbusSession::log(const QString &text)
{
    model()->postEvent(QStringLiteral("log"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz")) + QLatin1Char(' ') + text);
}

void ModbusSession::countError()
{
    ++m_errors;
    model()->update("errors", m_errors, kBus);
}

void ModbusSession::setMode(int mode)
{
    mode = qBound(0, mode, 2);
    m_mode = mode == 0 ? WriteMode::ReadOnly : mode == 1 ? WriteMode::Protected : WriteMode::Free;
    model()->update("write_mode", mode, kBus);
    log(mode == 0 ? tr("Write mode: read-only") : mode == 1 ? tr("Write mode: protected (marked registers, inside their limits)")
                                                            : tr("Write mode: FREE (everything that the protocol can write)"));
}

// One request, with the log of the bytes when it is asked for. `done` gets the parsed reply; a failure of the
// exchange itself (timeout, no connection) has ok == false and an error text.
void ModbusSession::exchange(const mb::Bytes &request, int priority, std::function<void(const mb::Reply &)> done)
{
    const QByteArray payload = toArray(request);
    if (m_verbose)
        log(QStringLiteral("-> ") + QString::fromLatin1(payload.toHex(' ')));
    query(kBus, payload,
          [this, request, done](const iwp::Response &r) {
              mb::Reply reply;
              if (!r.ok) {
                  reply.error = r.error.toStdString();
              } else {
                  if (m_verbose)
                      log(QStringLiteral("<- ") + QString::fromLatin1(r.data.toHex(' ')));
                  reply = mb::parseReply(request, toBytes(r.data));
              }
              done(reply);
          },
          priority, 1500);
}

void ModbusSession::cycle()
{
    if (m_busy || m_plans.empty())
        return;
    m_busy = true;
    m_next = 0;
    m_cycleStarted = QDateTime::currentMSecsSinceEpoch();
    readNext(m_generation);
}

void ModbusSession::readNext(int generation)
{
    if (generation != m_generation)
        return;
    if (m_next >= m_plans.size()) {
        m_busy = false;
        model()->update("cycle_ms", int(QDateTime::currentMSecsSinceEpoch() - m_cycleStarted), kBus);
        return;
    }
    const int index = int(m_next);
    const ReadPlan &p = m_plans[m_next];
    const mb::Bytes request = mb::readRequest(uint8_t(m_settings.unit), readFunction(p.area), p.span.address, p.span.count);
    exchange(request, 0, [this, generation, index](const mb::Reply &r) {
        if (generation != m_generation)
            return;
        const ReadPlan &plan = m_plans[size_t(index)];
        if (!r.ok) {
            const QString problem = QString::fromStdString(r.error);
            if (m_lastProblem.value(index) != problem) {   // once per kind of problem, not every cycle
                m_lastProblem[index] = problem;
                log(tr("Read of %1 %2..%3: %4")
                        .arg(QString::fromLatin1(areaId(plan.area)))
                        .arg(plan.span.address)
                        .arg(plan.span.address + plan.span.count - 1)
                        .arg(problem));
            }
            countError();
        } else {
            if (m_lastProblem.contains(index)) {
                m_lastProblem.remove(index);
                log(tr("Read of %1 %2: the device answers again").arg(QString::fromLatin1(areaId(plan.area))).arg(plan.span.address));
            }
            QVariantMap values;
            for (size_t i : plan.members) {
                const RegisterDef &d = m_settings.registers[i];
                const size_t at = size_t(d.address - plan.span.address);
                const QString key = QString::fromStdString(d.name);
                if (isBits(d.area)) {
                    values[key] = r.bits[at] != 0;
                } else {
                    double raw = 0;
                    if (!mb::decodeValue(d.format, &r.registers[at], r.registers.size() - at, m_settings.order(), raw))
                        continue;
                    values[key] = toEngineering(d, raw);
                }
            }
            for (auto it = values.cbegin(); it != values.cend(); ++it)
                m_last[it.key()] = it.value();
            model()->updateMany(values, kBus);
        }
        ++m_next;
        readNext(generation);
    });
}

void ModbusSession::onCommand(const QString &name, const QVariant &arg)
{
    if (name == QLatin1String("reload")) {
        reload();
    } else if (name == QLatin1String("mode")) {
        setMode(arg.toInt());
    } else if (name == QLatin1String("verbose")) {
        m_verbose = arg.toBool();
    } else if (name == QLatin1String("pollNow")) {
        cycle();
    } else if (name == QLatin1String("write")) {
        const QVariantMap m = arg.toMap();
        doWrite(m.value("name").toString(), m.value("value").toDouble());
    } else if (name == QLatin1String("readRaw")) {
        doReadRaw(arg.toMap());
    } else if (name == QLatin1String("writeRaw")) {
        doWriteRaw(arg.toMap());
    }
}

void ModbusSession::doWrite(const QString &name, double value)
{
    const RegisterDef *def = nullptr;
    for (const RegisterDef &d : m_settings.registers)
        if (QString::fromStdString(d.name) == name)
            def = &d;
    if (!def) {
        log(tr("Write %1: no such register in the map").arg(name));
        countError();
        return;
    }
    const Verdict v = checkWrite(m_mode, def, def->area, value);
    const QString old = m_last.contains(name) ? QString::number(m_last.value(name).toDouble(), 'g', 10) : QStringLiteral("?");
    if (!v.allowed) {
        log(tr("Write %1 = %2 REFUSED: %3").arg(name).arg(value).arg(QString::fromStdString(v.reason)));
        countError();
        return;
    }
    const uint8_t unit = uint8_t(m_settings.unit);
    mb::Bytes request;
    if (isBits(def->area)) {
        request = mb::writeSingleCoil(unit, uint16_t(def->address), value != 0.0);
    } else {
        double raw = 0;
        std::vector<uint16_t> regs;
        if (!toRaw(*def, value, raw) || !mb::encodeValue(def->format, raw, m_settings.order(), regs)) {
            log(tr("Write %1 = %2: the value does not fit the format %3").arg(name).arg(value).arg(QString::fromLatin1(mb::formatName(def->format))));
            countError();
            return;
        }
        request = regs.size() == 1 ? mb::writeSingleRegister(unit, uint16_t(def->address), regs[0])
                                   : mb::writeRegisters(unit, uint16_t(def->address), regs);
    }
    exchange(request, 10, [this, name, value, old](const mb::Reply &r) {
        if (r.ok) {
            log(tr("Write %1: %2 -> %3 OK").arg(name, old).arg(value));
            QMetaObject::invokeMethod(this, &ModbusSession::cycle, Qt::QueuedConnection);   // read the result back
        } else {
            log(tr("Write %1 = %2 FAILED: %3").arg(name).arg(value).arg(QString::fromStdString(r.error)));
            countError();
        }
    });
}

static bool parseArea(const QVariantMap &arg, Area &area)
{
    return areaFromId(arg.value("area").toString().toStdString(), area);
}

void ModbusSession::doReadRaw(const QVariantMap &arg)
{
    Area area;
    if (!parseArea(arg, area)) {
        log(tr("Read: unknown area"));
        return;
    }
    const int address = arg.value("address").toInt(), count = arg.value("count", 1).toInt();
    const mb::Bytes request = mb::readRequest(uint8_t(m_settings.unit), readFunction(area), uint16_t(address), uint16_t(count));
    if (request.empty()) {
        log(tr("Read: the address or the count is outside what a request can carry"));
        return;
    }
    exchange(request, 5, [this, area, address](const mb::Reply &r) {
        if (!r.ok) {
            log(tr("Read %1 %2: %3").arg(QString::fromLatin1(areaId(area))).arg(address).arg(QString::fromStdString(r.error)));
            countError();
            return;
        }
        QStringList items;
        if (isBits(area)) {
            for (size_t i = 0; i < r.bits.size(); ++i)
                items << QStringLiteral("[%1]=%2").arg(address + int(i)).arg(int(r.bits[i]));
        } else {
            for (size_t i = 0; i < r.registers.size(); ++i)
                items << QStringLiteral("[%1]=%2 (0x%3)").arg(address + int(i)).arg(r.registers[i]).arg(r.registers[i], 4, 16, QLatin1Char('0'));
        }
        log(tr("Read %1: %2").arg(QString::fromLatin1(areaId(area)), items.join(QStringLiteral("  "))));
    });
}

void ModbusSession::doWriteRaw(const QVariantMap &arg)
{
    Area area;
    if (!parseArea(arg, area)) {
        log(tr("Write: unknown area"));
        return;
    }
    const int address = arg.value("address").toInt();
    const QVariantList values = arg.value("values").toList();
    // raw access is not a register of the map: it needs the free mode (and the area must be writable at all)
    const Verdict v = checkWrite(m_mode, nullptr, area, 0);
    if (!v.allowed || m_mode != WriteMode::Free) {
        log(tr("Raw write %1 %2 REFUSED: %3").arg(QString::fromLatin1(areaId(area))).arg(address)
                .arg(v.allowed ? tr("raw writes need the free mode") : QString::fromStdString(v.reason)));
        countError();
        return;
    }
    const uint8_t unit = uint8_t(m_settings.unit);
    mb::Bytes request;
    if (isBits(area)) {
        std::vector<uint8_t> bits;
        for (const QVariant &x : values)
            bits.push_back(x.toDouble() != 0.0 ? 1 : 0);
        request = bits.size() == 1 ? mb::writeSingleCoil(unit, uint16_t(address), bits[0] != 0) : mb::writeCoils(unit, uint16_t(address), bits);
    } else {
        std::vector<uint16_t> regs;
        for (const QVariant &x : values) {
            const double d = x.toDouble();
            if (d < 0 || d > 65535) {
                log(tr("Raw write: %1 is not a 16 bit register value").arg(d));
                return;
            }
            regs.push_back(uint16_t(d));
        }
        request = regs.size() == 1 ? mb::writeSingleRegister(unit, uint16_t(address), regs[0]) : mb::writeRegisters(unit, uint16_t(address), regs);
    }
    if (request.empty()) {
        log(tr("Raw write: the address or the count is outside what a request can carry"));
        return;
    }
    exchange(request, 10, [this, area, address](const mb::Reply &r) {
        log(r.ok ? tr("Raw write %1 %2 OK").arg(QString::fromLatin1(areaId(area))).arg(address)
                 : tr("Raw write %1 %2 FAILED: %3").arg(QString::fromLatin1(areaId(area))).arg(address).arg(QString::fromStdString(r.error)));
        if (!r.ok)
            countError();
    });
}
