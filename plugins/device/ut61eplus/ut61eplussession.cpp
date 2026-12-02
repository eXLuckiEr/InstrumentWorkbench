#include "ut61eplussession.h"

#include <QSettings>
#include <QtGlobal>

#include "ut61core.h"

static const QString kData = QStringLiteral("data");
static const QString kPoll = QStringLiteral("measure");
// The meter shows a few new values per second; asking a little more often than that costs nothing.
static constexpr int kDefaultPeriodMs = 250;
static constexpr int kMinPeriodMs = 50;       // the meter needs ~80 ms to answer, faster only queues requests
static constexpr int kMaxPeriodMs = 60000;

Ut61EPlusSession::Ut61EPlusSession(const Endpoints &endpoints, iwp::DeviceModel *model, QObject *parent)
    : SessionBase(endpoints, model, parent)
{
    // Created here (UI thread, before the session moves to its worker); afterwards only postSample() / postClear().
    m_plot = model->addPlot(QStringLiteral("reading"));
    iwp::PlotSeriesInfo info;
    info.name = tr("Reading");
    info.regular = false;   // points polled from the meter, not a sampled stream
    m_plot->addSeries(info);

    // Cyclic request, started by setRunning().
    const auto request = ut61::buildRequest(ut61::kCmdMeasure);
    poll(kPoll, kDefaultPeriodMs, kData,
         QByteArray(reinterpret_cast<const char *>(request.data()), static_cast<qsizetype>(request.size())),
         [this](const iwp::Response &r) { onAnswer(r); });
}

void Ut61EPlusSession::applyPeriod(int ms)
{
    m_periodMs = qBound(kMinPeriodMs, ms, kMaxPeriodMs);
    setPollPeriod(kPoll, m_periodMs);
    model()->update(QStringLiteral("period_ms"), m_periodMs, kData);
}

void Ut61EPlusSession::onCommand(const QString &name, const QVariant &arg)
{
    if (name == QLatin1String("period"))
        applyPeriod(arg.toInt());
}

void Ut61EPlusSession::onStart()
{
    {
        QSettings s;
        s.beginGroup(QStringLiteral("ut61eplus"));
        applyPeriod(s.value(QStringLiteral("periodMs"), kDefaultPeriodMs).toInt());
    }
    m_readings = 0;
    m_lastAnswer.invalidate();
    m_meanIntervalMs = 0;
    m_plot->postClear();   // a new connection starts a new history
    setRunning();
}

void Ut61EPlusSession::onAnswer(const iwp::Response &response)
{
    if (!response.ok)
        return;   // the base class counts failures and turns the values stale
    const auto *p = reinterpret_cast<const uint8_t *>(response.data.constData());
    const std::vector<uint8_t> msg(p, p + response.data.size());
    ut61::Reading r;
    if (!ut61::parseMeasurement(msg, &r))
        return;   // some other message: not a measurement
    ++m_readings;

    QVariantMap values;
    if (r.numeric) {
        values.insert(QStringLiteral("value"), r.value);
        m_plot->postSample(0, static_cast<float>(r.value));
    }
    values.insert(QStringLiteral("text"), QString::fromStdString(r.text));
    values.insert(QStringLiteral("mode"), int(r.mode));
    const ut61::ModeInfo mi = ut61::modeInfo(r.mode);
    values.insert(QStringLiteral("mode_name"), QString::fromUtf8(mi.name));
    values.insert(QStringLiteral("unit"), QString::fromUtf8(mi.unit));
    values.insert(QStringLiteral("range"), int(r.range));
    values.insert(QStringLiteral("flags"), QString::fromStdString(ut61::hex({r.flags[0], r.flags[1]})));
    values.insert(QStringLiteral("tail"), QString::fromStdString(ut61::hex(r.tail)));
    values.insert(QStringLiteral("raw"), QString::fromStdString(ut61::hex(msg)));
    values.insert(QStringLiteral("readings"), m_readings);
    values.insert(QStringLiteral("latency_ms"), static_cast<qlonglong>(response.latencyMs));
    // how often answers really arrive (a smoothed mean of the intervals): what the OS and the meter allow, not what was asked
    if (m_lastAnswer.isValid()) {
        const double interval = static_cast<double>(m_lastAnswer.nsecsElapsed()) / 1e6;
        m_meanIntervalMs = m_meanIntervalMs > 0 ? 0.8 * m_meanIntervalMs + 0.2 * interval : interval;
        if (m_meanIntervalMs > 0)
            values.insert(QStringLiteral("rate"), 1000.0 / m_meanIntervalMs);
    }
    m_lastAnswer.start();
    model()->updateMany(values, kData);
}
