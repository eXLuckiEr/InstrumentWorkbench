#pragma once
#include <QObject>

#include "iwp/ifactories.h"

// A JTAG cable: Intel/Altera USB-Blaster II, endpoint of kind "jtag".
class UsbBlasterPlugin : public QObject, public iwp::IEndpointFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID IWP_ENDPOINT_FACTORY_IID FILE "usbblaster.json")
    Q_INTERFACES(iwp::IEndpointFactory)
public:
    QString kind() const override { return QStringLiteral("jtag"); }
    QString typeId() const override { return QStringLiteral("jtag-usbblaster"); }
    QString displayName() const override { return tr("JTAG cable (Intel USB-Blaster II: DE1-SoC, DE10...)"); }
    QVariantMap defaultConfig() const override;
    iwp::IEndpoint *create() override;
    iwp::ConfigEditor *createConfigEditor(QWidget *parent) override;
};
