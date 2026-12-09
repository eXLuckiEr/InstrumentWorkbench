#include "modbusplugin.h"

#include "iwp/icons.h"
#include "modbuspage.h"
#include "modbussession.h"

QList<iwp::EndpointRole> ModbusPlugin::endpointRoles() const
{
    iwp::EndpointRole bus;
    bus.role = QStringLiteral("bus");
    bus.kind = QStringLiteral("stream");
    bus.description = tr("Modbus: transport \"TCP\" (Modbus TCP, port 502) or \"Serial port\" (RTU, RS-485)");
    // "modbus": TCP framing on a TCP transport, RTU on a serial port. RTU over TCP to a gateway: "modbus-rtu".
    QVariantMap framing;
    framing["type"] = "modbus";
    bus.defaults["framing"] = framing;
    bus.defaults["port"] = 502;   // the serial transport ignores it
    return {bus};
}

iwp::SessionBase *ModbusPlugin::createSession(const QHash<QString, iwp::IEndpoint *> &endpoints, iwp::DeviceModel *model)
{
    return new ModbusSession(endpoints, model);
}

QWidget *ModbusPlugin::createPage(iwp::DeviceModel *model, QWidget *parent) { return new ModbusPage(model, parent); }

QIcon ModbusPlugin::icon() const { return iwp::themedIcon(QStringLiteral(":/iwp/modbus/icon.svg")); }
