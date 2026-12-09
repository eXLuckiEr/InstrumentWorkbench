#include "gwu2xjtagplugin.h"

#include "gwu2xjtagconfigeditor.h"
#include "gwu2xjtagendpoint.h"

QVariantMap Gwu2xJtagPlugin::defaultConfig() const
{
    QVariantMap cfg;
    cfg["device"] = "";      // the place on the USB bus ("20-1.3"); empty = the first GWU2X
    cfg["tckKhz"] = 6000;    // 120 kHz .. 30 MHz
    return cfg;
}

iwp::IEndpoint *Gwu2xJtagPlugin::create() { return new Gwu2xJtagEndpoint; }

iwp::ConfigEditor *Gwu2xJtagPlugin::createConfigEditor(QWidget *parent) { return new Gwu2xJtagConfigEditor(parent); }
