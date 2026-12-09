#pragma once
#include <QObject>

#include "iwp/ifactories.h"

// A JTAG cable: Gowin GWU2X (the Gowin USB cable and the boards with the chip), endpoint of kind "jtag".
class Gwu2xJtagPlugin : public QObject, public iwp::IEndpointFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID IWP_ENDPOINT_FACTORY_IID FILE "gwu2xjtag.json")
    Q_INTERFACES(iwp::IEndpointFactory)
public:
    QString kind() const override { return QStringLiteral("jtag"); }
    QString typeId() const override { return QStringLiteral("jtag-gwu2x"); }
    QString displayName() const override { return tr("JTAG cable (Gowin USB Cable GWU2X, Chromatic, T-FPGA...)"); }
    QVariantMap defaultConfig() const override;
    iwp::IEndpoint *create() override;
    iwp::ConfigEditor *createConfigEditor(QWidget *parent) override;
};
