#include "jtagplugin.h"

#include "iwp/icons.h"
#include "jtagpage.h"
#include "jtagsession.h"

QList<iwp::EndpointRole> JtagPlugin::endpointRoles() const
{
    iwp::EndpointRole cable;
    cable.role = QStringLiteral("cable");
    cable.kind = QStringLiteral("jtag");
    cable.description = tr("JTAG cable");
    return {cable};
}

iwp::SessionBase *JtagPlugin::createSession(const QHash<QString, iwp::IEndpoint *> &endpoints,
                                            iwp::DeviceModel *model)
{
    return new JtagSession(endpoints, model);
}

QWidget *JtagPlugin::createPage(iwp::DeviceModel *model, QWidget *parent)
{
    return new JtagPage(model, parent);
}

QIcon JtagPlugin::icon() const
{
    return iwp::themedIcon(QStringLiteral(":/iwp/jtag/icon.svg"));
}
