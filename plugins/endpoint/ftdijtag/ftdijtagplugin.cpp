#include "ftdijtagplugin.h"

#include "ftdijtagconfigeditor.h"
#include "ftdijtagendpoint.h"

QVariantMap FtdiJtagPlugin::defaultConfig() const
{
    QVariantMap cfg;
    cfg["device"] = "";        // the serial number; empty = the first FTDI chip with MPSSE
    cfg["tckKhz"] = 6000;
    cfg["layout"] = "auto";    // auto: Digilent cables get the Digilent layout, the others the standard one
    return cfg;
}

iwp::IEndpoint *FtdiJtagPlugin::create() { return new FtdiJtagEndpoint; }

iwp::ConfigEditor *FtdiJtagPlugin::createConfigEditor(QWidget *parent) { return new FtdiJtagConfigEditor(parent); }
