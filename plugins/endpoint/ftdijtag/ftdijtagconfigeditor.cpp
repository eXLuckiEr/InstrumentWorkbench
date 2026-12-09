#include "ftdijtagconfigeditor.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>

#include "d2xx.h"
#include "mpsse.h"

// All the settings are in one line: cable, TCK frequency, pins.
FtdiJtagConfigEditor::FtdiJtagConfigEditor(QWidget *parent) : iwp::FormConfigEditor(parent)
{
    auto *page = new QWidget;
    auto *row = new QHBoxLayout(page);
    row->setContentsMargins(0, 0, 0, 0);

    auto *cable = new QComboBox;
    cable->setEditable(true);
    cable->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    cable->setMinimumContentsLength(12);

    // Reads the list of the connected cables again (D2XX asks the driver every time). What was chosen stays chosen,
    // also when the cable is not connected at the moment.
    auto scan = [cable] {
        const QVariant chosen = cable->currentData();
        const QString chosenText = cable->currentText();
        const QSignalBlocker blocker(cable);
        cable->clear();
        cable->addItem(tr("the first FTDI chip with MPSSE"), QString());
        QString error;
        int found = 0;
        for (const d2xx::DeviceInfo &d : d2xx::Library::instance().devices(&error))
            if (d.mpsse()) {
                cable->addItem(d.text(), d.serial);
                ++found;
            }
        cable->setToolTip(!error.isEmpty() ? error : found == 0 ? tr("No FTDI cable with MPSSE was found. Connect it and press Rescan.")
                                                                : tr("%n FTDI cable(s) found", nullptr, found));
        const int at = chosen.isValid() ? cable->findData(chosen) : -1;
        if (at >= 0)
            cable->setCurrentIndex(at);
        else if (!chosenText.isEmpty() && cable->findText(chosenText) < 0)
            cable->setEditText(chosenText);   // a cable that is not connected now (or a typed serial) stays in the settings
        else
            cable->setCurrentIndex(0);
    };
    scan();

    auto *rescan = new QPushButton(tr("Rescan"));
    rescan->setToolTip(tr("Look for the connected cables again"));
    connect(rescan, &QPushButton::clicked, this, [scan] { scan(); });

    auto *tck = new QSpinBox;
    tck->setRange(1, 30000);
    tck->setSuffix(tr(" kHz"));

    auto *pins = new QComboBox;
    pins->addItem(tr("automatic"), QStringLiteral("auto"));
    pins->addItem(tr("standard FTDI"), QStringLiteral("standard"));
    pins->addItem(tr("Digilent HS2 / HS3"), QStringLiteral("digilent"));
    for (const jtag::NamedLayout &n : jtag::knownLayouts())
        pins->addItem(QString::fromUtf8(n.name), QString::fromLatin1(n.id));
    pins->addItem(tr("own values"), QStringLiteral("custom"));
    pins->setToolTip(tr("automatic: Digilent cables use the Digilent layout, the others the standard one.\n"
                        "standard FTDI: TCK, TDI, TDO, TMS = ADBUS0..3.\n"
                        "Digilent HS2 / HS3: the buffers are enabled.\n"
                        "the named boards and cables: their initial pin values (channel B of a FT2232 is chosen in the cable list).\n"
                        "own values: lowValue, lowDir, highValue, highDir from the JSON of the connection."));

    row->addWidget(new QLabel(tr("Cable")));
    row->addWidget(cable, 1);
    row->addWidget(rescan);
    row->addWidget(new QLabel(tr("TCK")));
    row->addWidget(tck);
    row->addWidget(new QLabel(tr("Pins")));
    row->addWidget(pins);

    setupPage(page);
    bindCombo(QStringLiteral("device"), cable);
    bindInt(QStringLiteral("tckKhz"), tck);
    bindCombo(QStringLiteral("layout"), pins);
}
