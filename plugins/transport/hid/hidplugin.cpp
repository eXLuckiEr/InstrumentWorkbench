#include "hidplugin.h"

#include "hidconfigeditor.h"
#include "hidtransport.h"

QVariantMap HidPlugin::defaultConfig() const
{
    QVariantMap cfg;
    cfg["device"] = "";           // "1a86:e429" (vendor:product in hexadecimal)
    cfg["reportSize"] = 64;
    cfg["reportFormat"] = "raw";   // raw | len
    return cfg;
}

iwp::ITransport *HidPlugin::create() { return new HidTransport; }

iwp::ConfigEditor *HidPlugin::createConfigEditor(QWidget *parent) { return new HidConfigEditor(parent); }
