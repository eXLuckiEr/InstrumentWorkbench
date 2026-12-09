# Modbus: a register browser for any Modbus TCP / RTU device (PLCs, drives, meters). The protocol is in
# sdk/include/iwp/modbuscore.h (framers "modbus-tcp" / "modbus-rtu"), the register map in modbusmap.h.
iwp_add_plugin(iwp_modbus
    SOURCES
        modbusmap.h
        modbussettings.h
        modbussettings.cpp
        modbusplugin.h
        modbusplugin.cpp
        modbussession.h
        modbussession.cpp
        modbuspage.h
        modbuspage.cpp)
