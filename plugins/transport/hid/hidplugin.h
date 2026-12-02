#pragma once
#include <QObject>

#include "iwp/ifactories.h"

class HidPlugin : public QObject, public iwp::ITransportFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID IWP_TRANSPORT_FACTORY_IID FILE "hid.json")
    Q_INTERFACES(iwp::ITransportFactory)
public:
    QString typeId() const override { return QStringLiteral("hid"); }
    QString displayName() const override { return tr("USB HID (bridge to a UART)"); }
    QVariantMap defaultConfig() const override;
    iwp::ITransport *create() override;
    iwp::ConfigEditor *createConfigEditor(QWidget *parent) override;
};
