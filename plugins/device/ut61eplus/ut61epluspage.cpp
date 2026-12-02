#include "ut61epluspage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

#include "iwp/plotview.h"

Ut61EPlusPage::Ut61EPlusPage(iwp::DeviceModel *model, QWidget *parent) : QWidget(parent), m_model(model)
{
    m_status = new QLabel;

    QFont big = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    big.setPointSize(44);
    big.setBold(true);
    m_value = new QLabel(QStringLiteral("-"));
    m_value->setFont(big);
    m_value->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_info = new QLabel;
    m_raw = new QLabel;
    m_raw->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_raw->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_raw->setWordWrap(true);
    m_raw->setToolTip(tr("The whole message of the meter. Press a button or turn the dial and watch which bytes change: "
                         "that is how the unmapped fields are worked out."));

    // How often the meter is asked. The meter itself shows only a few new values per second: asking more often
    // returns the same value again; the line below shows what really arrives.
    auto *rate = new QHBoxLayout;
    rate->addWidget(new QLabel(tr("Ask every:")));
    m_period = new QSpinBox;
    m_period->setRange(50, 60000);
    m_period->setSingleStep(50);
    m_period->setSuffix(tr(" ms"));
    m_period->setKeyboardTracking(false);   // a new value on Enter or when the field is left, not on every digit
    {
        QSettings s;
        s.beginGroup(QStringLiteral("ut61eplus"));
        m_period->setValue(s.value(QStringLiteral("periodMs"), 250).toInt());
    }
    m_period->setToolTip(tr("The meter shows only a few new values per second (about 2-3). A shorter period gives repeated "
                            "values, a longer one a sparser graph (use it for long recordings). The meter needs about "
                            "80 ms to answer, so values below 100 ms bring nothing."));
    m_periodHz = new QLabel;
    m_link = new QLabel;
    rate->addWidget(m_period);
    rate->addWidget(m_periodHz);
    rate->addSpacing(16);
    rate->addWidget(m_link, 1);
    updatePeriodText();
    connect(m_period, &QSpinBox::valueChanged, this, [this](int ms) {
        QSettings s;
        s.beginGroup(QStringLiteral("ut61eplus"));
        s.setValue(QStringLiteral("periodMs"), ms);
        updatePeriodText();
        m_model->sendCommand(QStringLiteral("period"), ms);
    });

    auto *root = new QVBoxLayout(this);
    root->addWidget(m_status);
    root->addLayout(rate);
    root->addWidget(m_value);
    root->addWidget(m_info);
    root->addWidget(m_raw);

    iwp::PlotBuffer *buffer = m_model->plot(QStringLiteral("reading"));
    if (buffer) {
        m_plot = new iwp::PlotView(buffer);
        m_plot->setMinimumHeight(240);
        m_plot->setXAxis(iwp::PlotView::XAxis::Time);

        auto *bar = new QHBoxLayout;
        bar->addWidget(new QLabel(tr("Window:")));
        m_window = new QComboBox;
        for (double s : {10.0, 30.0, 60.0, 300.0, 900.0, 3600.0})
            m_window->addItem(s >= 3600 ? tr("%1 h").arg(s / 3600) : s >= 60 ? tr("%1 min").arg(s / 60) : tr("%1 s").arg(s), s);
        m_window->setCurrentIndex(2);
        bar->addWidget(m_window);
        auto *autoY = new QCheckBox(tr("Auto Y"));
        autoY->setChecked(true);
        auto *pause = new QCheckBox(tr("Pause"));
        auto *clear = new QPushButton(tr("Clear"));
        bar->addWidget(autoY);
        bar->addWidget(pause);
        bar->addWidget(clear);
        bar->addStretch(1);

        connect(m_window, &QComboBox::currentIndexChanged, this, [this] { applyWindow(); });
        connect(autoY, &QCheckBox::toggled, m_plot, [this](bool on) {
            if (on)
                m_plot->setAutoRange(true);
        });
        connect(pause, &QCheckBox::toggled, m_plot, &iwp::PlotView::setPaused);
        connect(clear, &QPushButton::clicked, buffer, &iwp::PlotBuffer::postClear);
        applyWindow();

        root->addLayout(bar);
        root->addWidget(m_plot, 1);
    } else {
        root->addStretch(1);
    }

    connect(m_model, &iwp::DeviceModel::valueChanged, this, [this](const QString &, const QVariant &) { refresh(); });
    connect(m_model, &iwp::DeviceModel::staleChanged, this, [this](const QString &, bool) { refresh(); });
    connect(m_model, &iwp::DeviceModel::statusChanged, this, &Ut61EPlusPage::showStatus);
    refresh();
    showStatus(m_model->status(), m_model->statusMessage());
}

void Ut61EPlusPage::updatePeriodText()
{
    m_periodHz->setText(tr("(%1 per second)").arg(1000.0 / m_period->value(), 0, 'g', 3));
}

void Ut61EPlusPage::applyWindow()
{
    if (m_plot && m_window)
        m_plot->setWindowSeconds(m_window->currentData().toDouble());
}

void Ut61EPlusPage::refresh()
{
    const QString text = m_model->value(QStringLiteral("text"), QStringLiteral("-")).toString();
    const QString name = m_model->value(QStringLiteral("mode_name")).toString();
    const bool stale = m_model->isStale(QStringLiteral("text"));
    const QString unit = m_model->value(QStringLiteral("unit")).toString();
    m_value->setText(unit.isEmpty() ? text : text + QLatin1Char(' ') + unit);
    m_value->setEnabled(!stale);   // greyed out when the meter does not answer
    if (m_model->value(QStringLiteral("mode")).isValid()) {
        const int mode = m_model->value(QStringLiteral("mode")).toInt();
        m_info->setText(tr("Mode: %1   Range: %2   Flags: %3   Readings: %4")
                            .arg(name.isEmpty() ? tr("0x%1 (unknown)").arg(QString::number(mode, 16).rightJustified(2, QLatin1Char('0')).toUpper()) : name)
                            .arg(m_model->value(QStringLiteral("range")).toInt())
                            .arg(m_model->value(QStringLiteral("flags")).toString())
                            .arg(m_model->value(QStringLiteral("readings")).toULongLong()));
        m_raw->setText(m_model->value(QStringLiteral("raw")).toString());
    } else {
        m_info->clear();
        m_raw->clear();
    }
    if (m_model->value(QStringLiteral("rate")).isValid())
        m_link->setText(tr("Answers: %1 per second, answer time %2 ms")
                            .arg(m_model->value(QStringLiteral("rate")).toDouble(), 0, 'f', 1)
                            .arg(m_model->value(QStringLiteral("latency_ms")).toLongLong()));
    else
        m_link->clear();
}

void Ut61EPlusPage::showStatus(iwp::DeviceModel::Status status, const QString &message)
{
    static const char *names[] = {"Stopped", "Connecting", "Starting", "Running", "Offline", "Error"};
    m_status->setText(QLatin1String(names[int(status)]) + (message.isEmpty() ? QString() : QStringLiteral(" - ") + message));
    m_status->setStyleSheet(status == iwp::DeviceModel::Status::Running ? QStringLiteral("color: #2e7d32;")
                                                                        : QStringLiteral("color: #c62828;"));
}
