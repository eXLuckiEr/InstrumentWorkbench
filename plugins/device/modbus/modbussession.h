#pragma once
#include <QByteArray>
#include <QHash>
#include <QTimer>
#include <vector>

#include "iwp/session.h"
#include "modbussettings.h"

// One Modbus device (the "unit") behind the endpoint "bus" (kind "stream", framing "modbus-tcp" / "modbus-rtu" /
// "modbus" = by the transport). The session reads the whole register map in a cycle (neighbours share a request),
// converts the values and writes the writes that the write mode allows.
//
// Model: one key per register of the map (the name; a bit is a bool, a register a double in engineering units),
// "write_mode" (0 read-only, 1 protected, 2 free; every connection starts with 0), "cycle_ms" (duration of the last
// read of the whole map), "errors" (failed or refused requests since the start).
// Events: channel "log" (QString: the journal of writes, errors and, with "verbose", the bytes of every request).
// Commands from the page:
//   "reload"                          read the settings again (after the page has saved them)
//   "mode"      int                   the write mode
//   "write"     {name, value}         write a register of the map (engineering units; a bit: 0/1)
//   "readRaw"   {area, address, count}              read anything: the result goes to the log
//   "writeRaw"  {area, address, values(list of numbers)}   write raw registers / bits (the "free" mode only)
//   "verbose"   bool                  log the bytes of every request
//   "pollNow"                         read the map now
class ModbusSession : public iwp::SessionBase
{
    Q_OBJECT
public:
    ModbusSession(const Endpoints &endpoints, iwp::DeviceModel *model, QObject *parent = nullptr);

protected:
    void onStart() override;
    void onStopped() override;
    void onCommand(const QString &name, const QVariant &arg) override;

private:
    void reload();
    void cycle();
    void readNext(int generation);
    void exchange(const iwp::modbus::Bytes &request, int priority, std::function<void(const iwp::modbus::Reply &)> done);
    void doWrite(const QString &name, double value);
    void doReadRaw(const QVariantMap &arg);
    void doWriteRaw(const QVariantMap &arg);
    void setMode(int mode);
    void log(const QString &text);
    void countError();

    ModbusSettings m_settings;
    std::vector<modbusmap::ReadPlan> m_plans;
    QHash<QString, QVariant> m_last;     // the last values, for "old value" in the journal
    QTimer *m_timer = nullptr;
    modbusmap::WriteMode m_mode = modbusmap::WriteMode::ReadOnly;
    bool m_busy = false;
    bool m_verbose = false;
    int m_generation = 0;                // changes with the map: answers of an old cycle are dropped
    size_t m_next = 0;
    qint64 m_cycleStarted = 0;
    int m_errors = 0;
    QHash<int, QString> m_lastProblem;   // per plan: the last problem that was logged (not repeated every cycle)
};
