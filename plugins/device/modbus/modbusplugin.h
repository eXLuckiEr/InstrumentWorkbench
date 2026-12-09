#pragma once
#include <QObject>

#include "iwp/ifactories.h"

// A Modbus device (PLC, drive, meter) over Modbus TCP or RTU: register browser with a register map.
class ModbusPlugin : public QObject, public iwp::IDeviceFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID IWP_DEVICE_FACTORY_IID FILE "modbus.json")
    Q_INTERFACES(iwp::IDeviceFactory)
public:
    QString deviceId() const override { return QStringLiteral("modbus"); }
    QString displayName() const override { return tr("Modbus (TCP / RTU)"); }
    QIcon icon() const override;
    QList<iwp::EndpointRole> endpointRoles() const override;
    iwp::SessionBase *createSession(const QHash<QString, iwp::IEndpoint *> &endpoints, iwp::DeviceModel *model) override;
    QWidget *createPage(iwp::DeviceModel *model, QWidget *parent) override;
};
