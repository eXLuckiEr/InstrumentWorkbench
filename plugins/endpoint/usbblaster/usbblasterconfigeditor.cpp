#include "usbblasterconfigeditor.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>

#include "libusbdyn.h"
#include "usbblaster.h"

// Both settings in one line: cable (with Rescan) and the firmware file.
UsbBlasterConfigEditor::UsbBlasterConfigEditor(QWidget *parent) : iwp::FormConfigEditor(parent)
{
    auto *page = new QWidget;
    auto *row = new QHBoxLayout(page);
    row->setContentsMargins(0, 0, 0, 0);

    auto *cable = new QComboBox;
    cable->setEditable(true);
    cable->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    cable->setMinimumContentsLength(12);
    auto scan = [cable] {
        const QVariant chosen = cable->currentData();
        const QString chosenText = cable->currentText();
        const QSignalBlocker blocker(cable);
        cable->clear();
        cable->addItem(tr("the first USB-Blaster II"), QString());
        QString error;
        int found = 0;
        for (const usb::DeviceInfo &d : usb::Library::instance().list(jtag::blaster::kVid, &error)) {
            if (d.pid != jtag::blaster::kPidReady && d.pid != jtag::blaster::kPidUninitialized)
                continue;
            const QString state = d.pid == jtag::blaster::kPidReady ? tr("ready") : tr("no firmware");
            cable->addItem(tr("USB-Blaster II (%1) [%2]").arg(state, d.path), d.path);
            ++found;
        }
        cable->setToolTip(!error.isEmpty() ? error : found == 0 ? tr("No USB-Blaster II was found. Connect it and press Rescan.")
                                                                : tr("%n USB-Blaster II found", nullptr, found));
        const int at = chosen.isValid() ? cable->findData(chosen) : -1;
        if (at >= 0)
            cable->setCurrentIndex(at);
        else if (!chosenText.isEmpty() && cable->findText(chosenText) < 0)
            cable->setEditText(chosenText);
        else
            cable->setCurrentIndex(0);
    };
    scan();
    auto *rescan = new QPushButton(tr("Rescan"));
    rescan->setToolTip(tr("Look for the connected cables again"));
    connect(rescan, &QPushButton::clicked, this, [scan] { scan(); });

    auto *firmware = new QLineEdit;
    firmware->setPlaceholderText(tr("blaster_6810.hex (needed only while the cable has no firmware)"));
    firmware->setToolTip(tr("The firmware of the USB-Blaster II is in the Quartus installation. It is loaded into the RAM of the cable "
                            "when the cable is connected (as Quartus does); nothing is written permanently."));
    auto *browse = new QPushButton(QStringLiteral("..."));
    browse->setFixedWidth(32);

    row->addWidget(new QLabel(tr("Cable")));
    row->addWidget(cable, 1);
    row->addWidget(rescan);
    row->addWidget(new QLabel(tr("Firmware")));
    row->addWidget(firmware, 2);
    row->addWidget(browse);

    setupPage(page);
    bindCombo(QStringLiteral("device"), cable);
    // the button opens a file dialog; the text of the field is the setting
    bindFile(QStringLiteral("firmware"), firmware, browse, tr("Firmware of the USB-Blaster II"));
}
