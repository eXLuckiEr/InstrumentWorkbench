#pragma once
#include <QElapsedTimer>

#include "iwp/plotbuffer.h"
#include "iwp/session.h"

// UNI-T UT61E+: asks for a measurement a few times a second (one request = one answer, the format is in ut61core.h)
// and publishes what the display shows. The numbers also go to the plot buffer "reading" (irregular points).
//
// Model keys: value (double, the last numeric reading), text (as displayed, "OL" when overloaded),
//             mode (int), mode_name (text, empty for a code that is not known), unit (text, empty when the mode does not fix it), range (int),
//             flags (hex of the two flag bytes), tail (hex), raw (hex of the whole message), readings (count),
//             period_ms (the poll period in force), latency_ms (request to answer), rate (answers per second, measured)
// Settings: QSettings group "ut61eplus", key periodMs (read when the session starts); the command "period" (ms)
// changes it while running.
class Ut61EPlusSession : public iwp::SessionBase
{
    Q_OBJECT
public:
    Ut61EPlusSession(const Endpoints &endpoints, iwp::DeviceModel *model, QObject *parent = nullptr);

protected:
    void onStart() override;
    void onCommand(const QString &name, const QVariant &arg) override;

private:
    void onAnswer(const iwp::Response &response);
    void applyPeriod(int ms);

    iwp::PlotBuffer *m_plot = nullptr;
    quint64 m_readings = 0;
    int m_periodMs = 250;
    QElapsedTimer m_lastAnswer;
    double m_meanIntervalMs = 0;
};
