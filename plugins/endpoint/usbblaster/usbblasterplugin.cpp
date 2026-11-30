#include "usbblasterplugin.h"

#include "usbblasterconfigeditor.h"
#include "usbblasterendpoint.h"

QVariantMap UsbBlasterPlugin::defaultConfig() const
{
    QVariantMap cfg;
    cfg["device"] = "";      // the place on the USB bus ("20-1.3"); empty = the first USB-Blaster II
    cfg["firmware"] = "";    // blaster_6810.hex of Quartus; needed only while the cable has no firmware (09fb:6010)
    return cfg;
}

iwp::IEndpoint *UsbBlasterPlugin::create() { return new UsbBlasterEndpoint; }

iwp::ConfigEditor *UsbBlasterPlugin::createConfigEditor(QWidget *parent) { return new UsbBlasterConfigEditor(parent); }
