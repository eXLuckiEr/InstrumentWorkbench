#pragma once
#include <QObject>

#include "iwp/ifactories.h"

// A JTAG cable that is reached over TCP with the XVC protocol: endpoint of kind "jtag".
class XvcPlugin : public QObject, public iwp::IEndpointFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID IWP_ENDPOINT_FACTORY_IID FILE "xvc.json")
    Q_INTERFACES(iwp::IEndpointFactory)
public:
    QString kind() const override { return QStringLiteral("jtag"); }
    QString typeId() const override { return QStringLiteral("jtag-xvc"); }
    QString displayName() const override { return tr("JTAG cable over XVC (TCP)"); }
    QVariantMap defaultConfig() const override;
    iwp::IEndpoint *create() override;
    iwp::ConfigEditor *createConfigEditor(QWidget *parent) override;
};
