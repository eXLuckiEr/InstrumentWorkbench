#include "hidconfigeditor.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>

#include "hidapidyn.h"

HidConfigEditor::HidConfigEditor(QWidget *parent) : iwp::FormConfigEditor(parent)
{
    // Everything in one line: device (with Rescan), report size, report format.
    auto *page = new QWidget;
    auto *layout = new QHBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);

    auto *device = new QComboBox;
    device->setEditable(true);
    device->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    device->setMinimumContentsLength(20);
    auto scan = [device] {
        const QVariant chosen = device->currentData();
        const QString chosenText = device->currentText();
        const QSignalBlocker blocker(device);
        device->clear();
        QString error;
        int found = 0;
        if (hidapi::Library::instance().load(&error)) {
            for (const hidapi::DeviceInfo &d : hidapi::Library::instance().list()) {
                if (d.usagePage == 0x01 || d.usagePage == 0x0D)   // keyboards, mice, touch pads
                    continue;
                QString key = QStringLiteral("%1:%2").arg(d.vid, 4, 16, QLatin1Char('0')).arg(d.pid, 4, 16, QLatin1Char('0'));
                if (!d.serial.isEmpty())
                    key += QLatin1Char(':') + d.serial;
                device->addItem(d.text(), key);
                ++found;
            }
        }
        device->setToolTip(!error.isEmpty() ? error : found == 0 ? tr("No HID device was found. Connect it and press Rescan, or type vendor:product (hexadecimal).")
                                                                 : tr("%n HID device(s) found", nullptr, found));
        const int at = chosen.isValid() ? device->findData(chosen) : -1;
        if (at >= 0)
            device->setCurrentIndex(at);
        else if (!chosenText.isEmpty())
            device->setEditText(chosenText);
        else
            device->setCurrentIndex(found > 0 ? 0 : -1);
    };
    scan();
    auto *rescan = new QPushButton(tr("Rescan"));
    rescan->setToolTip(tr("Look for the connected HID devices again"));
    connect(rescan, &QPushButton::clicked, this, [scan] { scan(); });
    auto *size = new QSpinBox;
    size->setRange(1, 1023);
    size->setValue(64);
    size->setSuffix(tr(" bytes"));
    size->setToolTip(tr("Size of one input/output report without the report id"));

    auto *format = new QComboBox;
    format->addItem(tr("Raw"));
    format->addItem(tr("Length byte first"));
    format->setToolTip(tr("Raw: reports are passed on as they are. Length byte first: the first byte of a report is "
                          "the number of data bytes after it."));

    layout->addWidget(new QLabel(tr("Device")));
    layout->addWidget(device, 1);
    layout->addWidget(rescan);
    layout->addWidget(new QLabel(tr("Report")));
    layout->addWidget(size);
    layout->addWidget(new QLabel(tr("Format")));
    layout->addWidget(format);

    setupPage(page);
    bindCombo(QStringLiteral("device"), device);
    bindInt(QStringLiteral("reportSize"), size);
    bindComboValues(QStringLiteral("reportFormat"), format, {QStringLiteral("raw"), QStringLiteral("len")});
}
