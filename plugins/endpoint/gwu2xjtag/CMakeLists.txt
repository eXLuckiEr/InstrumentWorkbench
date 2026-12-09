# JTAG cable: Gowin GWU2X, the USB-JTAG bridge of the Gowin USB cable (PL-U2X-Cable) and of boards that carry the
# chip. The USB is reached through libusb-1.0, which is loaded when the cable is opened (QLibrary): nothing is
# linked, so the plugin builds and loads everywhere, and a missing library is reported to the user. The libusb
# wrapper is the one of the USB-Blaster plugin (it is compiled into this plugin too, plugins do not share code at
# run time). The protocol is in plugins/device/jtag/gwu2x.h.
iwp_add_plugin(iwp_gwu2xjtag
    SOURCES
        gwu2xjtagplugin.h
        gwu2xjtagplugin.cpp
        gwu2xjtagendpoint.h
        gwu2xjtagendpoint.cpp
        gwu2xjtagconfigeditor.h
        gwu2xjtagconfigeditor.cpp
        ../usbblaster/libusbdyn.h
        ../usbblaster/libusbdyn.cpp)
target_include_directories(iwp_gwu2xjtag PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../device/jtag"
    "${CMAKE_CURRENT_SOURCE_DIR}/../usbblaster")
