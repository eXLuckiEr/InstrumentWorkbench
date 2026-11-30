# JTAG cable over the Xilinx Virtual Cable protocol (TCP): Vivado hw_server, boards that run an XVC server,
# small XVC programs for FTDI cables. The packing of the requests is in plugins/device/jtag/xvc.h.
find_package(Qt6 QUIET COMPONENTS Network)
if(NOT Qt6Network_FOUND)
    message(WARNING "Qt6 Network module not found: plugin 'endpoint/xvc' is skipped.")
    return()
endif()

iwp_add_plugin(iwp_xvc
    SOURCES
        xvcplugin.h
        xvcplugin.cpp
        xvcendpoint.h
        xvcendpoint.cpp
        xvcconfigeditor.h
        xvcconfigeditor.cpp
    LIBS Qt6::Network)
target_include_directories(iwp_xvc PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../device/jtag")
