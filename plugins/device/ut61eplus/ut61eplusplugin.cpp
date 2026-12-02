#include "ut61eplusplugin.h"

#include "iwp/icons.h"
#include "ut61eplusframer.h"
#include "ut61epluspage.h"
#include "ut61eplussession.h"

QList<iwp::EndpointRole> Ut61EPlusPlugin::endpointRoles() const
{
    iwp::EndpointRole data;
    data.role = QStringLiteral("data");
    data.kind = QStringLiteral("stream");
    data.description = tr("PC link of the meter (USB HID bridge, transport \"USB HID\")");
    // What the USB HID transport needs for the meter with the WCH bridge (confirmed on a UT61E+).
    data.defaults["device"] = "1a86:e429";
    data.defaults["reportFormat"] = "len";
    data.defaults["reportSize"] = 64;
    return {data};
}

iwp::SessionBase *Ut61EPlusPlugin::createSession(const QHash<QString, iwp::IEndpoint *> &endpoints, iwp::DeviceModel *model)
{
    return new Ut61EPlusSession(endpoints, model);
}

std::unique_ptr<iwp::IFramer> Ut61EPlusPlugin::createFramer(const QString &role)
{
    Q_UNUSED(role)
    return std::make_unique<Ut61Framer>();
}

QWidget *Ut61EPlusPlugin::createPage(iwp::DeviceModel *model, QWidget *parent)
{
    return new Ut61EPlusPage(model, parent);
}

QIcon Ut61EPlusPlugin::icon() const
{
    return iwp::themedIcon(QStringLiteral(":/iwp/ut61eplus/icon.svg"));
}
