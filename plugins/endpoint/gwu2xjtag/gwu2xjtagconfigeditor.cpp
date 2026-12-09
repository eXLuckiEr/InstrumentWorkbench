#include "gwu2xjtagconfigeditor.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>

#include "gwu2x.h"
#include "libusbdyn.h"

Gwu2xJtagConfigEditor::Gwu2xJtagConfigEditor(QWidget *parent) : iwp::FormConfigEditor(parent)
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
        cable->addItem(tr("the first GWU2X"), QString());
        QString error;
        int found = 0;
        for (const usb::DeviceInfo &d : usb::Library::instance().list(jtag::gwu2x::kVid, &error)) {
            if (d.pid != jtag::gwu2x::kPid)
                continue;
            cable->addItem(tr("Gowin GWU2X [%1]").arg(d.path), d.path);
            ++found;
        }
        cable->setToolTip(!error.isEmpty() ? error : found == 0 ? tr("No Gowin GWU2X was found. Connect it and press Rescan.")
                                                                : tr("%n Gowin GWU2X found", nullptr, found));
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

    auto *tck = new QSpinBox;
    tck->setRange(int(jtag::gwu2x::kMinHz / 1000.0) + 1, int(jtag::gwu2x::kMaxHz / 1000.0));
    tck->setSuffix(tr(" kHz"));
    tck->setToolTip(tr("TCK is 60 MHz divided by a whole number: the cable takes the nearest frequency that is not above this one."));

    row->addWidget(new QLabel(tr("Cable")));
    row->addWidget(cable, 1);
    row->addWidget(rescan);
    row->addWidget(new QLabel(tr("TCK")));
    row->addWidget(tck);

    setupPage(page);
    bindCombo(QStringLiteral("device"), cable);
    bindInt(QStringLiteral("tckKhz"), tck);
}
