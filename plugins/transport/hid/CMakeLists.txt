# USB HID as a byte stream (UART-over-HID bridges such as the WCH CH9329 or the Silicon Labs CP2110 in multimeters
# and other instruments). hidapi is loaded when the port is opened (QLibrary): nothing is linked, so the plugin builds
# and loads everywhere, and a missing library is reported to the user (macOS: brew install hidapi).
iwp_add_plugin(iwp_hid
    SOURCES
        hidplugin.h
        hidplugin.cpp
        hidtransport.h
        hidtransport.cpp
        hidconfigeditor.h
        hidconfigeditor.cpp
        hidapidyn.h
        hidapidyn.cpp)
