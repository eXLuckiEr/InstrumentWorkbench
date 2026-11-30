# JTAG cable: Intel/Altera USB-Blaster II (built into DE1-SoC, DE10 boards and others). The USB is reached through
# libusb-1.0, which is loaded when the cable is opened (QLibrary): nothing is linked, so the plugin builds and loads
# everywhere, and a missing library is reported to the user. The protocol is in plugins/device/jtag/usbblaster.h.
iwp_add_plugin(iwp_usbblaster
    SOURCES
        usbblasterplugin.h
        usbblasterplugin.cpp
        usbblasterendpoint.h
        usbblasterendpoint.cpp
        usbblasterconfigeditor.h
        usbblasterconfigeditor.cpp
        libusbdyn.h
        libusbdyn.cpp)
target_include_directories(iwp_usbblaster PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../device/jtag")
