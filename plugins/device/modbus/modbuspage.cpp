#include "modbuspage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace modbusmap;
namespace mb = iwp::modbus;

static const char *kFormats[] = {"u16", "s16", "u32", "s32", "f32", "u64", "s64", "f64"};

static QString numberText(double v) { return std::isnan(v) ? QString() : QString::number(v, 'g', 12); }

static double parseNumber(QString text, bool *ok)
{
    text.replace(QLatin1Char(','), QLatin1Char('.'));
    return text.trimmed().toDouble(ok);
}

ModbusPage::ModbusPage(iwp::DeviceModel *model, QWidget *parent) : QWidget(parent), m_model(model)
{
    // ---- write mode and the status
    m_mode = new QComboBox;
    m_mode->addItem(tr("Read only"));
    m_mode->addItem(tr("Protected"));
    m_mode->addItem(tr("FREE"));
    m_mode->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_mode->setMinimumContentsLength(10);
    m_mode->setToolTip(tr("Every connection starts read-only.\nProtected: only the registers marked \"W\" in the table and only within "
                          "Min..Max.\nFree: any holding register or coil, no limits."));
    m_banner = new QLabel;
    m_status = new QLabel;
    m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);   // a long message must not widen the window
    m_status->setMinimumWidth(0);

    // ---- settings of the device
    m_unit = new QSpinBox;
    m_unit->setRange(0, 255);
    m_unit->setToolTip(tr("Unit id (slave address). Modbus TCP devices often accept any, or 1 / 255."));
    m_period = new QSpinBox;
    m_period->setRange(10, 600000);
    m_period->setSuffix(tr(" ms"));
    m_period->setToolTip(tr("Time between two reads of the whole map"));
    m_gap = new QSpinBox;
    m_gap->setRange(0, 125);
    m_gap->setToolTip(tr("Registers that may be read and thrown away to join two requests into one"));
    m_wordOrder = new QComboBox;
    m_wordOrder->addItem(tr("high word first (AB CD)"));
    m_wordOrder->addItem(tr("low word first (CD AB)"));
    m_wordOrder->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_wordOrder->setMinimumContentsLength(12);
    m_wordOrder->setToolTip(tr("Order of the registers of a 32 / 64 bit value"));
    m_byteSwap = new QCheckBox(tr("swap bytes"));
    m_byteSwap->setToolTip(tr("The two bytes inside every register are swapped (BA DC)"));
    m_traditional = new QCheckBox(tr("addresses like 40001"));
    m_traditional->setToolTip(tr("Show and enter addresses as in the documentation of PLCs (0xxxx coils, 1xxxx discrete inputs, "
                                 "3xxxx input registers, 4xxxx holding registers, counting from 1)"));
    m_verbose = new QCheckBox(tr("log bytes"));

    auto *apply = new QPushButton(tr("Apply"));
    apply->setToolTip(tr("Check the map, save it and use it now"));
    auto *add = new QPushButton(tr("Add"));
    auto *remove = new QPushButton(tr("Remove"));
    auto *import = new QPushButton(tr("Import..."));
    auto *exportButton = new QPushButton(tr("Export..."));

    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Write")));
    top->addWidget(m_mode);
    top->addWidget(m_banner, 1);
    top->addWidget(m_status);

    auto *settings = new QHBoxLayout;
    settings->addWidget(new QLabel(tr("Unit")));
    settings->addWidget(m_unit);
    settings->addWidget(new QLabel(tr("Read every")));
    settings->addWidget(m_period);
    settings->addWidget(new QLabel(tr("Gap")));
    settings->addWidget(m_gap);
    settings->addWidget(m_wordOrder);
    settings->addWidget(m_byteSwap);
    settings->addWidget(m_traditional);
    settings->addWidget(m_verbose);
    settings->addStretch(1);

    auto *buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch(1);
    buttons->addWidget(import);
    buttons->addWidget(exportButton);
    buttons->addWidget(apply);

    // ---- the table
    m_table = new QTableWidget(0, cCount);
    m_table->setHorizontalHeaderLabels({tr("Name"), tr("Area"), tr("Address"), tr("Format"), tr("Scale"), tr("Offset"), tr("Unit"),
                                        tr("W"), tr("Min"), tr("Max"), tr("Value"), tr("Set (Enter)")});
    // Fixed starting widths, the user can drag them; the table scrolls sideways when it is wider than the window.
    // (ResizeToContents made the page, and with it the window, as wide as the whole table.)
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    const int widths[] = {130, 80, 80, 64, 64, 64, 56, 34, 64, 64, 90, 110};
    for (int c = 0; c < cCount; ++c)
        m_table->setColumnWidth(c, widths[c]);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    m_table->setMinimumSize(200, 120);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setToolTip(tr("W: the register may be written in the protected mode. Value: the value read, in engineering units "
                           "(raw * scale + offset). Type a value into the last column and press Enter to write it."));

    // ---- raw access
    m_rawArea = new QComboBox;
    for (Area a : {Area::Holding, Area::Input, Area::Coil, Area::Discrete})
        m_rawArea->addItem(QString::fromLatin1(areaId(a)), QString::fromLatin1(areaId(a)));
    m_rawAddress = new QLineEdit;
    m_rawAddress->setPlaceholderText(tr("address"));
    m_rawAddress->setMaximumWidth(110);
    m_rawValues = new QLineEdit;
    m_rawValues->setPlaceholderText(tr("count to read, or values to write (raw, separated by spaces)"));
    auto *readRaw = new QPushButton(tr("Read"));
    auto *writeRaw = new QPushButton(tr("Write"));
    writeRaw->setToolTip(tr("Needs the free mode"));
    auto *raw = new QHBoxLayout;
    raw->addWidget(new QLabel(tr("Raw")));
    raw->addWidget(m_rawArea);
    raw->addWidget(m_rawAddress);
    raw->addWidget(m_rawValues, 1);
    raw->addWidget(readRaw);
    raw->addWidget(writeRaw);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(5000);
    m_log->setToolTip(tr("Journal: writes (with the old value), refused writes, errors, and the bytes of the requests if \"log bytes\" is on"));

    auto *lower = new QWidget;
    auto *lowerLayout = new QVBoxLayout(lower);
    lowerLayout->setContentsMargins(0, 0, 0, 0);
    lowerLayout->addLayout(raw);
    lowerLayout->addWidget(m_log);
    auto *split = new QSplitter(Qt::Vertical);
    split->addWidget(m_table);
    split->addWidget(lower);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addLayout(settings);
    layout->addLayout(buttons);
    layout->addWidget(split, 1);

    // ---- the settings in the controls
    ModbusSettings s = ModbusSettings::load();
    if (s.registers.empty()) {   // a first start: a small example that shows the format
        RegisterDef d;
        d.name = "example";
        d.address = 0;
        d.writable = true;
        d.min = 0;
        d.max = 100;
        s.registers.push_back(d);
    }
    fill(s);

    // ---- connections
    connect(add, &QPushButton::clicked, this, [this] {
        RegisterDef d;
        int n = 1;
        QString name;
        do
            name = QStringLiteral("reg%1").arg(n++);
        while (rowOf(name) >= 0);
        d.name = name.toStdString();
        if (m_table->rowCount() > 0) {   // the next address after the last row
            const int last = m_table->rowCount() - 1;
            Area a = Area::Holding;
            areaFromId(qobject_cast<QComboBox *>(m_table->cellWidget(last, cArea))->currentData().toString().toStdString(), a);
            int addr = 0;
            if (parseAddress(a, m_table->item(last, cAddress)->text().toStdString(), m_traditionalShown, addr))
                d.address = std::min(addr + 1, 65535);
            d.area = a;
        }
        addRow(d);
        m_table->scrollToBottom();
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        const QList<QTableWidgetSelectionRange> ranges = m_table->selectedRanges();
        for (int i = ranges.size() - 1; i >= 0; --i)
            for (int r = ranges[i].bottomRow(); r >= ranges[i].topRow(); --r)
                m_table->removeRow(r);
    });
    connect(apply, &QPushButton::clicked, this, &ModbusPage::apply);
    connect(import, &QPushButton::clicked, this, &ModbusPage::importMap);
    connect(exportButton, &QPushButton::clicked, this, &ModbusPage::exportMap);
    connect(readRaw, &QPushButton::clicked, this, &ModbusPage::rawRead);
    connect(writeRaw, &QPushButton::clicked, this, &ModbusPage::rawWrite);
    connect(m_table, &QTableWidget::itemChanged, this, &ModbusPage::tableEdited);
    connect(m_mode, &QComboBox::activated, this, [this](int i) { m_model->sendCommand(QStringLiteral("mode"), i); });
    connect(m_verbose, &QCheckBox::toggled, this, [this](bool on) { m_model->sendCommand(QStringLiteral("verbose"), on); });
    connect(m_traditional, &QCheckBox::toggled, this, [this](bool on) {
        ModbusSettings now;
        QString error;
        if (m_filling)
            return;
        if (!read(now, &error)) {   // the table must be readable in the old form to be shown in the new one
            m_log->appendPlainText(error);
            const QSignalBlocker b(m_traditional);
            m_traditional->setChecked(!on);
            return;
        }
        now.traditionalAddresses = on;
        fill(now);
    });

    connect(m_model, &iwp::DeviceModel::valueChanged, this, [this](const QString &key, const QVariant &) { showValue(key); });
    connect(m_model, &iwp::DeviceModel::staleChanged, this, [this](const QString &key, bool) { showValue(key); });
    connect(m_model, &iwp::DeviceModel::statusChanged, this, [this] { showStatus(); });
    connect(m_model, &iwp::DeviceModel::eventPosted, this, [this](const QString &channel, const QVariant &payload) {
        if (channel == QLatin1String("log"))
            m_log->appendPlainText(payload.toString());
    });
    for (const QString &key : m_model->keys())
        showValue(key);
    showMode(m_model->value(QStringLiteral("write_mode"), 0).toInt());
    showStatus();
}

// ---------------------------------------------------------------------------------------------- the table

void ModbusPage::fill(const ModbusSettings &s)
{
    m_filling = true;
    {
        const QSignalBlocker b1(m_unit), b2(m_period), b3(m_gap), b4(m_wordOrder), b5(m_byteSwap), b6(m_traditional);
        m_unit->setValue(s.unit);
        m_period->setValue(s.periodMs);
        m_gap->setValue(s.maxGap);
        m_wordOrder->setCurrentIndex(s.lowWordFirst ? 1 : 0);
        m_byteSwap->setChecked(s.byteSwap);
        m_traditional->setChecked(s.traditionalAddresses);
    }
    m_traditionalShown = s.traditionalAddresses;
    {
        const QSignalBlocker b(m_table);
        m_table->setRowCount(0);
        for (const RegisterDef &d : s.registers)
            addRow(d);
    }
    m_filling = false;
    for (const QString &key : m_model->keys())
        showValue(key);
}

void ModbusPage::addRow(const RegisterDef &d)
{
    const QSignalBlocker blocker(m_table);
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    auto text = [](const QString &t) { return new QTableWidgetItem(t); };
    m_table->setItem(row, cName, text(QString::fromStdString(d.name)));
    auto *area = new QComboBox;
    for (Area a : {Area::Holding, Area::Input, Area::Coil, Area::Discrete})
        area->addItem(QString::fromLatin1(areaId(a)), QString::fromLatin1(areaId(a)));
    area->setCurrentIndex(area->findData(QString::fromLatin1(areaId(d.area))));
    m_table->setCellWidget(row, cArea, area);
    m_table->setItem(row, cAddress, text(QString::fromStdString(displayAddress(d.area, d.address, m_traditionalShown))));
    auto *format = new QComboBox;
    for (const char *f : kFormats)
        format->addItem(QString::fromLatin1(f));
    format->setCurrentText(QString::fromLatin1(mb::formatName(d.format)));
    format->setEnabled(!isBits(d.area));
    m_table->setCellWidget(row, cFormat, format);
    connect(area, &QComboBox::currentIndexChanged, this, [this, area, format](int) {
        format->setEnabled(area->currentData().toString() != QLatin1String("coil") && area->currentData().toString() != QLatin1String("discrete"));
    });
    m_table->setItem(row, cScale, text(numberText(d.scale)));
    m_table->setItem(row, cOffset, text(numberText(d.offset)));
    m_table->setItem(row, cUnit, text(QString::fromStdString(d.unit)));
    auto *w = new QTableWidgetItem;
    w->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    w->setCheckState(d.writable ? Qt::Checked : Qt::Unchecked);
    m_table->setItem(row, cWritable, w);
    m_table->setItem(row, cMin, text(numberText(d.min)));
    m_table->setItem(row, cMax, text(numberText(d.max)));
    auto *value = text(QString());
    value->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    m_table->setItem(row, cValue, value);
    m_table->setItem(row, cSet, text(QString()));
}

bool ModbusPage::read(ModbusSettings &s, QString *error) const
{
    auto bad = [error](const QString &t) {
        if (error)
            *error = t;
        return false;
    };
    s = ModbusSettings();
    s.unit = m_unit->value();
    s.periodMs = m_period->value();
    s.maxGap = m_gap->value();
    s.lowWordFirst = m_wordOrder->currentIndex() == 1;
    s.byteSwap = m_byteSwap->isChecked();
    s.traditionalAddresses = m_traditionalShown;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        RegisterDef d;
        d.name = m_table->item(row, cName)->text().trimmed().toStdString();
        const QString shown = QString::fromStdString(d.name);
        if (!areaFromId(qobject_cast<QComboBox *>(m_table->cellWidget(row, cArea))->currentData().toString().toStdString(), d.area))
            return bad(tr("Row %1: unknown area").arg(row + 1));
        if (!parseAddress(d.area, m_table->item(row, cAddress)->text().trimmed().toStdString(), m_traditionalShown, d.address))
            return bad(tr("'%1': bad address '%2'").arg(shown, m_table->item(row, cAddress)->text()));
        bool ok = true;
        d.format = mb::formatFromName(qobject_cast<QComboBox *>(m_table->cellWidget(row, cFormat))->currentText().toStdString(), &ok);
        auto number = [&](int column, double fallback, double &out) {
            const QString t = m_table->item(row, column)->text().trimmed();
            if (t.isEmpty()) {
                out = fallback;
                return true;
            }
            bool good = false;
            out = parseNumber(t, &good);
            return good;
        };
        if (!number(cScale, 1.0, d.scale) || !number(cOffset, 0.0, d.offset) || !number(cMin, kNone, d.min) || !number(cMax, kNone, d.max))
            return bad(tr("'%1': a number is not valid").arg(shown));
        d.unit = m_table->item(row, cUnit)->text().trimmed().toStdString();
        d.writable = m_table->item(row, cWritable)->checkState() == Qt::Checked;
        s.registers.push_back(d);
    }
    std::string problem;
    if (!validate(s.registers, problem))
        return bad(QString::fromStdString(problem));
    return true;
}

void ModbusPage::apply()
{
    ModbusSettings s;
    QString error;
    if (!read(s, &error)) {
        m_log->appendPlainText(tr("The map is not applied: %1").arg(error));
        return;
    }
    s.save();
    m_model->sendCommand(QStringLiteral("reload"));
    m_log->appendPlainText(tr("Map saved: %n register(s)", nullptr, int(s.registers.size())));
}

void ModbusPage::importMap()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Import register map"), QString(), tr("Register map (*.json)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        m_log->appendPlainText(tr("Cannot open %1").arg(path));
        return;
    }
    ModbusSettings s;
    QString error;
    if (!ModbusSettings::fromJson(f.readAll(), s, &error)) {
        m_log->appendPlainText(tr("%1: %2").arg(path, error));
        return;
    }
    fill(s);
    apply();
}

void ModbusPage::exportMap()
{
    ModbusSettings s;
    QString error;
    if (!read(s, &error)) {
        m_log->appendPlainText(tr("Not exported: %1").arg(error));
        return;
    }
    const QString path = QFileDialog::getSaveFileName(this, tr("Export register map"), QStringLiteral("modbus_map.json"), tr("Register map (*.json)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(s.toJson()) < 0)
        m_log->appendPlainText(tr("Cannot write %1").arg(path));
}

int ModbusPage::rowOf(const QString &name) const
{
    for (int row = 0; row < m_table->rowCount(); ++row)
        if (m_table->item(row, cName) && m_table->item(row, cName)->text().trimmed() == name)
            return row;
    return -1;
}

// ---------------------------------------------------------------------------------------------- the live values

void ModbusPage::showValue(const QString &key)
{
    if (key == QLatin1String("write_mode")) {
        showMode(m_model->value(key, 0).toInt());
        return;
    }
    const int row = rowOf(key);
    if (row < 0)
        return;
    const QVariant v = m_model->value(key);
    QString text;
    if (v.typeId() == QMetaType::Bool)
        text = v.toBool() ? QStringLiteral("1") : QStringLiteral("0");
    else
        text = QString::number(v.toDouble(), 'g', 10);
    QTableWidgetItem *item = m_table->item(row, cValue);
    item->setText(text);
    item->setForeground(m_model->isStale(key) ? palette().color(QPalette::Disabled, QPalette::Text) : palette().color(QPalette::Text));
}

void ModbusPage::showMode(int mode)
{
    const QSignalBlocker b(m_mode);
    m_mode->setCurrentIndex(qBound(0, mode, 2));
    if (mode == 0) {
        m_banner->setText(QString());
        m_banner->setStyleSheet(QString());
    } else {
        m_banner->setText(mode == 1 ? tr("  WRITE ENABLED (protected)  ") : tr("  WRITE ENABLED: EVERYTHING  "));
        m_banner->setStyleSheet(QStringLiteral("background:%1;color:white;font-weight:bold;border-radius:3px;").arg(mode == 1 ? "#c77d00" : "#c62828"));
    }
}

void ModbusPage::showStatus()
{
    m_status->setText(m_model->statusMessage());
    if (m_model->status() != iwp::DeviceModel::Status::Running && m_model->status() != iwp::DeviceModel::Status::Offline)
        showMode(0);   // not connected: the session starts read-only on the next connect
}

// ---------------------------------------------------------------------------------------------- writing

void ModbusPage::tableEdited(QTableWidgetItem *item)
{
    if (m_filling || item->column() != cSet || item->text().trimmed().isEmpty())
        return;
    const QString name = m_table->item(item->row(), cName)->text().trimmed();
    QString t = item->text().trimmed().toLower();
    double value = 0;
    bool ok = true;
    if (t == QLatin1String("on") || t == QLatin1String("true"))
        value = 1;
    else if (t == QLatin1String("off") || t == QLatin1String("false"))
        value = 0;
    else
        value = parseNumber(t, &ok);
    {
        const QSignalBlocker b(m_table);
        item->setText(QString());
    }
    if (!ok) {
        m_log->appendPlainText(tr("'%1' is not a number").arg(t));
        return;
    }
    QVariantMap arg;
    arg["name"] = name;
    arg["value"] = value;
    m_model->sendCommand(QStringLiteral("write"), arg);
}

bool ModbusPage::rawArgs(QVariantMap &out) const
{
    Area a = Area::Holding;
    areaFromId(m_rawArea->currentData().toString().toStdString(), a);
    int address = 0;
    if (!parseAddress(a, m_rawAddress->text().trimmed().toStdString(), m_traditionalShown, address)) {
        m_log->appendPlainText(tr("Raw: bad address"));
        return false;
    }
    out["area"] = QString::fromLatin1(areaId(a));
    out["address"] = address;
    return true;
}

void ModbusPage::rawRead()
{
    QVariantMap arg;
    if (!rawArgs(arg))
        return;
    bool ok = true;
    const int count = m_rawValues->text().trimmed().isEmpty() ? 1 : m_rawValues->text().trimmed().toInt(&ok);
    if (!ok || count < 1) {
        m_log->appendPlainText(tr("Raw: the count to read is not a number"));
        return;
    }
    arg["count"] = count;
    m_model->sendCommand(QStringLiteral("readRaw"), arg);
}

void ModbusPage::rawWrite()
{
    QVariantMap arg;
    if (!rawArgs(arg))
        return;
    QVariantList values;
    for (const QString &t : m_rawValues->text().split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts)) {
        bool ok = false;
        const double v = parseNumber(t, &ok);
        if (!ok) {
            m_log->appendPlainText(tr("Raw: '%1' is not a number").arg(t));
            return;
        }
        values << v;
    }
    if (values.isEmpty()) {
        m_log->appendPlainText(tr("Raw: nothing to write"));
        return;
    }
    arg["values"] = values;
    m_model->sendCommand(QStringLiteral("writeRaw"), arg);
}
