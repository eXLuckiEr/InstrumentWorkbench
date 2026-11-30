# JTAG cable on an FTDI MPSSE chip (FT2232H, FT232H, FT4232H): Digilent HS2/HS3 and the programmers on Digilent
# boards, home made cables. The chip is driven through FTDI's D2XX library, which is loaded when the cable is
# opened (QLibrary): nothing is linked, so the plugin builds and loads everywhere, and a missing library is
# reported to the user. On Windows ftd2xx.dll comes with the FTDI driver, so no driver has to be replaced.
# The MPSSE commands are made by plugins/device/jtag/mpsse.h.
iwp_add_plugin(iwp_ftdijtag
    SOURCES
        ftdijtagplugin.h
        ftdijtagplugin.cpp
        ftdijtagendpoint.h
        ftdijtagendpoint.cpp
        ftdijtagconfigeditor.h
        ftdijtagconfigeditor.cpp
        d2xx.h
        d2xx.cpp)
target_include_directories(iwp_ftdijtag PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../device/jtag")
