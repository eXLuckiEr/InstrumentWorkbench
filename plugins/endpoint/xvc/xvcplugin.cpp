#include "xvcplugin.h"

#include "xvcconfigeditor.h"
#include "xvcendpoint.h"

QVariantMap XvcPlugin::defaultConfig() const
{
    QVariantMap cfg;
    cfg["host"] = "127.0.0.1";
    cfg["port"] = 2542;
    cfg["tckKhz"] = 6000;
    return cfg;
}

iwp::IEndpoint *XvcPlugin::create() { return new XvcEndpoint; }

iwp::ConfigEditor *XvcPlugin::createConfigEditor(QWidget *parent) { return new XvcConfigEditor(parent); }
