#pragma once
#include <QObject>

#include "iwp/ifactories.h"

class Ut61EPlusPlugin : public QObject, public iwp::IDeviceFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID IWP_DEVICE_FACTORY_IID FILE "ut61eplus.json")
    Q_INTERFACES(iwp::IDeviceFactory)
public:
    QString deviceId() const override { return QStringLiteral("ut61eplus"); }
    QString displayName() const override { return tr("UNI-T UT61E+ multimeter"); }
    QIcon icon() const override;
    QList<iwp::EndpointRole> endpointRoles() const override;
    iwp::SessionBase *createSession(const QHash<QString, iwp::IEndpoint *> &endpoints, iwp::DeviceModel *model) override;
    std::unique_ptr<iwp::IFramer> createFramer(const QString &role) override;
    QWidget *createPage(iwp::DeviceModel *model, QWidget *parent) override;
};
