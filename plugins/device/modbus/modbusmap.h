#pragma once
// The register map of the Modbus device plugin, without Qt: what a register is, how its value is converted, how the
// reads are planned and what may be written. The tests are in tools/modbusmap_test.cpp.
#include <cmath>
#include <limits>
#include <set>
#include <string>
#include <vector>

#include "iwp/modbuscore.h"

namespace modbusmap {

namespace mb = iwp::modbus;

enum class Area { Holding, Input, Coil, Discrete };

inline const char *areaId(Area a)
{
    switch (a) {
    case Area::Holding: return "holding";
    case Area::Input: return "input";
    case Area::Coil: return "coil";
    default: return "discrete";
    }
}

inline bool areaFromId(const std::string &id, Area &out)
{
    for (Area a : {Area::Holding, Area::Input, Area::Coil, Area::Discrete})
        if (id == areaId(a)) {
            out = a;
            return true;
        }
    return false;
}

inline bool isBits(Area a) { return a == Area::Coil || a == Area::Discrete; }
// Only holding registers and coils can be written, the two other areas are read-only by the protocol.
inline bool canBeWritten(Area a) { return a == Area::Holding || a == Area::Coil; }

inline uint8_t readFunction(Area a)
{
    switch (a) {
    case Area::Holding: return mb::ReadHoldingRegisters;
    case Area::Input: return mb::ReadInputRegisters;
    case Area::Coil: return mb::ReadCoils;
    default: return mb::ReadDiscreteInputs;
    }
}

constexpr double kNone = std::numeric_limits<double>::quiet_NaN();

struct RegisterDef {
    std::string name;                         // the key in the device model
    Area area = Area::Holding;
    int address = 0;                          // as on the wire (0 based)
    mb::Format format = mb::Format::U16;      // coils and discrete inputs are one bit, the format is ignored
    double scale = 1.0;                       // value = raw * scale + offset
    double offset = 0.0;
    std::string unit;
    bool writable = false;                    // may be written in the "protected" mode
    double min = kNone, max = kNone;          // the limits of a write in the "protected" mode (NaN = none)

    int words() const { return isBits(area) ? 1 : mb::formatWords(format); }
};

inline double toEngineering(const RegisterDef &d, double raw) { return raw * d.scale + d.offset; }

// False when the scale is zero or the number cannot be represented.
inline bool toRaw(const RegisterDef &d, double engineering, double &raw)
{
    if (d.scale == 0.0 || !std::isfinite(engineering))
        return false;
    raw = (engineering - d.offset) / d.scale;
    return std::isfinite(raw);
}

// ------------------------------------------------------------------------------------------------ the map

inline bool validName(const std::string &n)
{
    if (n.empty())
        return false;
    for (char c : n)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
            return false;
    return true;
}

// Names are unique and usable as keys, every register lies inside the address space.
inline bool validate(const std::vector<RegisterDef> &defs, std::string &error)
{
    std::set<std::string> names;
    for (const RegisterDef &d : defs) {
        if (!validName(d.name)) {
            error = "bad name '" + d.name + "' (letters, digits and _ only)";
            return false;
        }
        if (!names.insert(d.name).second) {
            error = "the name '" + d.name + "' is used twice";
            return false;
        }
        if (d.address < 0 || d.address + d.words() > 0x10000) {
            error = "'" + d.name + "': the address is outside 0..65535";
            return false;
        }
        if (d.scale == 0.0) {
            error = "'" + d.name + "': the scale is zero";
            return false;
        }
        if (!std::isnan(d.min) && !std::isnan(d.max) && d.min > d.max) {
            error = "'" + d.name + "': min is above max";
            return false;
        }
    }
    return true;
}

// ------------------------------------------------------------------------------------------------ polling

struct ReadPlan {
    Area area = Area::Holding;
    mb::Span span;                  // what one request reads (the gaps included)
    std::vector<size_t> members;    // indexes of the registers of the map that lie in it
};

// Which requests read the whole map. A request never exceeds the limits of the protocol (or the smaller ones given:
// some devices answer less than 125 registers); neighbours that are at most `maxGap` apart share a request.
inline std::vector<ReadPlan> planReads(const std::vector<RegisterDef> &defs, int maxGap, int maxRegisters = mb::kMaxReadRegisters,
                                       int maxBits = mb::kMaxReadBits)
{
    std::vector<ReadPlan> plans;
    for (Area area : {Area::Holding, Area::Input, Area::Coil, Area::Discrete}) {
        std::vector<mb::Span> wanted;
        for (const RegisterDef &d : defs)
            if (d.area == area)
                wanted.push_back({uint16_t(d.address), uint16_t(d.words())});
        const int limit = std::max(1, std::min(isBits(area) ? maxBits : maxRegisters, isBits(area) ? mb::kMaxReadBits : mb::kMaxReadRegisters));
        for (const mb::Span &s : mb::groupSpans(wanted, std::max(0, maxGap), limit)) {
            ReadPlan p;
            p.area = area;
            p.span = s;
            for (size_t i = 0; i < defs.size(); ++i) {
                const RegisterDef &d = defs[i];
                if (d.area == area && d.address >= s.address && d.address + d.words() <= s.address + s.count)
                    p.members.push_back(i);
            }
            plans.push_back(p);
        }
    }
    return plans;
}

// ------------------------------------------------------------------------------------------------ writing

// "readonly": nothing is written. "protected": only the registers of the map that are marked writable, and only
// inside their limits. "free": anything that the protocol can write, the map and the limits are not asked.
// The mode is not saved with the settings: every connection starts read-only.
enum class WriteMode { ReadOnly, Protected, Free };

struct Verdict {
    bool allowed = false;
    std::string reason;   // why not
};

// `def` is the register of the map that is written, or nullptr for an address that is not in the map.
inline Verdict checkWrite(WriteMode mode, const RegisterDef *def, Area area, double engineeringValue)
{
    Verdict v;
    if (mode == WriteMode::ReadOnly) {
        v.reason = "writing is switched off (read-only mode)";
        return v;
    }
    if (!canBeWritten(def ? def->area : area)) {
        v.reason = "this area cannot be written (input registers and discrete inputs are read-only)";
        return v;
    }
    if (mode == WriteMode::Free) {
        v.allowed = true;
        return v;
    }
    if (!def) {
        v.reason = "the address is not in the register map (allowed only in the free mode)";
        return v;
    }
    if (!def->writable) {
        v.reason = "'" + def->name + "' is not marked as writable (the free mode ignores this)";
        return v;
    }
    if (!std::isnan(def->min) && engineeringValue < def->min) {
        v.reason = "the value is below the minimum of '" + def->name + "'";
        return v;
    }
    if (!std::isnan(def->max) && engineeringValue > def->max) {
        v.reason = "the value is above the maximum of '" + def->name + "'";
        return v;
    }
    v.allowed = true;
    return v;
}

// ------------------------------------------------------------------------------------------------ addresses

// The way people write addresses in PLC documentation: 40001 is holding register 0, 30001 input register 0, 00001
// coil 0, 10001 discrete input 0. Above 9999 the six digit form is used (400001).
inline int addressBase(Area a, bool sixDigits)
{
    int b = 0;
    switch (a) {
    case Area::Coil: b = 0; break;
    case Area::Discrete: b = 1; break;
    case Area::Input: b = 3; break;
    default: b = 4; break;
    }
    return b * (sixDigits ? 100000 : 10000);
}

inline std::string displayAddress(Area a, int address, bool traditional)
{
    if (!traditional)
        return std::to_string(address);
    const bool six = address + 1 > 9999;
    int n = addressBase(a, six) + address + 1;
    std::string s = std::to_string(n);
    const size_t width = six ? 6 : 5;
    if (s.size() < width)
        s.insert(0, width - s.size(), '0');
    return s;
}

// The inverse. The text is a number: for the traditional form it must belong to `area` (a 4xxxx number is not accepted
// for an input register), for the plain form it is the wire address (decimal or 0x hex). False when it does not parse.
inline bool parseAddress(Area a, const std::string &text, bool traditional, int &out)
{
    if (text.empty())
        return false;
    char *end = nullptr;
    const long n = std::strtol(text.c_str(), &end, traditional ? 10 : 0);
    if (*end != '\0' || n < 0)
        return false;
    if (!traditional) {
        if (n > 0xFFFF)
            return false;
        out = int(n);
        return true;
    }
    for (bool six : {false, true}) {
        const int base = addressBase(a, six);
        const long lo = base + 1, hi = base + (six ? 65536 : 9999);
        if (text.size() == (six ? 6u : 5u) && n >= lo && n <= hi) {
            out = int(n - base - 1);
            return true;
        }
    }
    return false;
}

} // namespace modbusmap
