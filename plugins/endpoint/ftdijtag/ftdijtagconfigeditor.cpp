#include "ftdijtagconfigeditor.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QSpinBox>

#include "d2xx.h"

// All the settings are in one line: cable, TCK frequency, pins.
FtdiJtagConfigEditor::FtdiJtagConfigEditor(QWidget *parent) : iwp::FormConfigEditor(parent)
{
    auto *page = new QWidget;
    auto *row = new QHBoxLayout(page);
    row->setContentsMargins(0, 0, 0, 0);

    auto *cable = new QComboBox;
    cable->setEditable(true);
    cable->addItem(tr("the first FTDI chip with MPSSE"), QString());
    QString error;
    for (const d2xx::DeviceInfo &d : d2xx::Library::instance().devices(&error))
        if (d.mpsse())
            cable->addItem(d.text(), d.serial);
    if (!error.isEmpty())
        cable->setToolTip(error);
    cable->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    cable->setMinimumContentsLength(12);

    auto *tck = new QSpinBox;
    tck->setRange(1, 30000);
    tck->setSuffix(tr(" kHz"));

    auto *pins = new QComboBox;
    pins->addItem(tr("automatic"), QStringLiteral("auto"));
    pins->addItem(tr("standard FTDI"), QStringLiteral("standard"));
    pins->addItem(tr("Digilent HS2 / HS3"), QStringLiteral("digilent"));
    pins->addItem(tr("own values"), QStringLiteral("custom"));
    pins->setToolTip(tr("automatic: Digilent cables use the Digilent layout, the others the standard one.\n"
                        "standard FTDI: TCK, TDI, TDO, TMS = ADBUS0..3.\n"
                        "Digilent HS2 / HS3: the buffers are enabled.\n"
                        "own values: lowValue, lowDir, highValue, highDir from the JSON of the connection."));

    row->addWidget(new QLabel(tr("Cable")));
    row->addWidget(cable, 1);
    row->addWidget(new QLabel(tr("TCK")));
    row->addWidget(tck);
    row->addWidget(new QLabel(tr("Pins")));
    row->addWidget(pins);

    setupPage(page);
    bindCombo(QStringLiteral("device"), cable);
    bindInt(QStringLiteral("tckKhz"), tck);
    bindCombo(QStringLiteral("layout"), pins);
}
