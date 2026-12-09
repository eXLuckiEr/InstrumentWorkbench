#pragma once
#include <QByteArray>
#include <QString>
#include <vector>

#include "modbusmap.h"

// What the user edits: the register map and how the device is read. Kept in QSettings (group "modbus") as JSON; the
// page saves it, the session reads it when it starts and on "reload". The same JSON is the file of "Import / Export".
// The write mode is NOT here on purpose: every connection starts read-only.
struct ModbusSettings {
    int unit = 1;                    // the address of the slave (the "unit id" of Modbus TCP)
    int periodMs = 500;              // between two reads of the whole map
    int maxGap = 4;                  // registers that may be read and thrown away to join two requests
    int maxRegisters = 125;          // at most this many registers in one request (some devices answer less)
    bool traditionalAddresses = false;   // show 40001 instead of 0
    bool lowWordFirst = false;       // 32 / 64 bit values: the least significant register first
    bool byteSwap = false;           // the two bytes of a register are swapped
    std::vector<modbusmap::RegisterDef> registers;

    static ModbusSettings load();
    void save() const;

    QByteArray toJson() const;
    static bool fromJson(const QByteArray &json, ModbusSettings &out, QString *error);

    iwp::modbus::Order order() const { return {lowWordFirst, byteSwap}; }
};
