#pragma once
// BSDL (IEEE 1149.1 Boundary Scan Description Language) reader, without Qt (tested by tools/jtagcore_test.cpp).
//
// It reads the subset of VHDL that vendors really use: entity name, the PHYSICAL_PIN_MAP generic, the port list,
// the pin map of the package, instruction length / opcodes / capture pattern, IDCODE, and the boundary register
// (cell number, type, port, function, safe value, control cell, disable value). Everything else (comments,
// REGISTER_ACCESS, compliance patterns, 1149.6 attributes...) is skipped, not an error.
//
// Bit order used everywhere in this module: the strings of a BSDL are written MSB first. The first bit that is
// shifted IN or OUT is the LAST character (LSB). The boundary register is numbered from the cell that is
// closest to TDO: cell 0 is the first bit shifted out.
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace jtag {

enum class CellFunc { Input, Output2, Output3, Control, ControlR, Bidir, Internal, Clock, Observe, Unknown };

struct Cell {
    int index = 0;
    std::string type;        // BC_1, BC_2, BC_7...
    std::string port;        // empty for "*" (a cell that belongs to no port)
    int portIndex = -1;      // PORT(3): 3; -1 for a scalar port
    CellFunc func = CellFunc::Unknown;
    char safe = 'X';
    int ccell = -1;          // the control cell of an output3 / bidir cell
    char disval = 'X';       // the value of the control cell that disables (tri-states) the output
    char disrslt = 'Z';
};

struct Port {
    std::string name;
    std::string mode;        // in, out, inout, buffer, linkage
    bool vector = false;
    int left = 0, right = 0; // bit_vector (left to|downto right)
};

struct Instruction {
    std::string name;
    std::vector<std::string> opcodes;   // MSB first; a few instructions have several codes
};

struct Device {
    std::string entity;
    std::string package;     // the pin map that was chosen
    int irLength = 0;
    std::string irCapture;   // MSB first, may contain X
    std::vector<Instruction> instructions;
    std::string idcode;      // 32 characters 0/1/X, MSB first; empty: no IDCODE register
    int boundaryLength = 0;
    std::vector<Cell> cells;
    std::map<std::string, Port> ports;
    std::map<std::string, std::vector<std::string>> pins;   // port -> balls (a vector port has several)
    double tckMaxHz = 0;

    // The first opcode of an instruction, empty if the device has no such instruction. Case does not matter.
    std::string opcode(const std::string &name) const;
    bool hasInstruction(const std::string &name) const { return !opcode(name).empty(); }
    // True when the boundary register really describes pins (the HPS of Cyclone V has one dummy cell).
    bool hasBoundary() const;
    // The ball of a port; for a vector port `index` is the number in PORT(index). Empty if unknown.
    std::string ball(const std::string &port, int index = -1) const;
    // 32 bit value of the IDCODE register against the pattern (X in the pattern matches anything).
    bool matchesIdcode(uint32_t id) const;
};

namespace detail {

inline std::string trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

inline std::string lower(std::string s)
{
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline std::string upper(std::string s)
{
    for (char &c : s)
        c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// VHDL comments (-- to the end of the line), not inside a string literal.
inline std::string stripComments(const std::string &s)
{
    std::string o;
    o.reserve(s.size());
    bool str = false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '\n')
            str = false;   // a string never spans lines
        else if (c == '"')
            str = !str;
        if (!str && c == '-' && i + 1 < s.size() && s[i + 1] == '-') {
            while (i < s.size() && s[i] != '\n')
                ++i;
            if (i < s.size())
                o += '\n';
            continue;
        }
        o += c;
    }
    return o;
}

// Splits at `sep` outside parentheses and string literals.
inline std::vector<std::string> splitTop(const std::string &s, char sep)
{
    std::vector<std::string> out;
    std::string cur;
    int depth = 0;
    bool str = false;
    for (const char c : s) {
        if (c == '"')
            str = !str;
        if (!str) {
            if (c == '(')
                ++depth;
            else if (c == ')' && depth > 0)
                --depth;
            else if (c == sep && depth == 0) {
                out.push_back(cur);
                cur.clear();
                continue;
            }
        }
        cur += c;
    }
    out.push_back(cur);
    return out;
}

// "abc" & "def"  ->  abcdef (every string literal of the text, joined).
inline std::string stringsOf(const std::string &s)
{
    std::string out;
    bool str = false;
    for (const char c : s) {
        if (c == '"') {
            str = !str;
            continue;
        }
        if (str)
            out += c;
    }
    return out;
}

inline bool isWord(const std::string &s, size_t pos, size_t len)
{
    auto isId = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    return (pos == 0 || !isId(s[pos - 1])) && (pos + len >= s.size() || !isId(s[pos + len]));
}

// Position of the whole word `w` (lower case) in `lowered`, from `from`; npos if there is none.
inline size_t findWord(const std::string &lowered, const std::string &w, size_t from = 0)
{
    for (size_t p = lowered.find(w, from); p != std::string::npos; p = lowered.find(w, p + 1))
        if (isWord(lowered, p, w.size()))
            return p;
    return std::string::npos;
}

inline CellFunc funcOf(const std::string &f)
{
    const std::string l = lower(f);
    if (l == "input") return CellFunc::Input;
    if (l == "output2") return CellFunc::Output2;
    if (l == "output3") return CellFunc::Output3;
    if (l == "control") return CellFunc::Control;
    if (l == "controlr") return CellFunc::ControlR;
    if (l == "bidir") return CellFunc::Bidir;
    if (l == "internal") return CellFunc::Internal;
    if (l == "clock") return CellFunc::Clock;
    if (l == "observe_only") return CellFunc::Observe;
    return CellFunc::Unknown;
}

inline char bitChar(const std::string &s)
{
    const std::string t = upper(trim(s));
    return t.empty() ? 'X' : t[0];
}

// "NAME(3)" -> NAME and 3.
inline void splitIndex(const std::string &s, std::string &name, int &index)
{
    const std::string t = trim(s);
    const size_t p = t.find('(');
    if (p == std::string::npos) {
        name = t;
        index = -1;
        return;
    }
    name = trim(t.substr(0, p));
    index = std::atoi(t.c_str() + p + 1);
}

} // namespace detail

inline std::string Device::opcode(const std::string &name) const
{
    const std::string want = detail::lower(name);
    for (const Instruction &i : instructions)
        if (detail::lower(i.name) == want && !i.opcodes.empty())
            return i.opcodes.front();
    return std::string();
}

inline bool Device::hasBoundary() const
{
    for (const Cell &c : cells)
        if (!c.port.empty() && (c.func == CellFunc::Input || c.func == CellFunc::Bidir))
            return true;
    return false;
}

inline std::string Device::ball(const std::string &port, int index) const
{
    const auto it = pins.find(port);
    if (it == pins.end() || it->second.empty())
        return std::string();
    if (index < 0 || it->second.size() == 1)
        return it->second.front();
    const auto pt = ports.find(port);
    int pos = index;
    if (pt != ports.end() && pt->second.vector)
        pos = pt->second.left <= pt->second.right ? index - pt->second.left : pt->second.left - index;
    if (pos < 0 || size_t(pos) >= it->second.size())
        return std::string();
    return it->second[size_t(pos)];
}

inline bool Device::matchesIdcode(uint32_t id) const
{
    if (idcode.size() != 32)
        return false;
    for (int bit = 0; bit < 32; ++bit) {
        const char p = idcode[size_t(31 - bit)];
        if (p == 'X')
            continue;
        if ((p == '1') != (((id >> bit) & 1u) != 0))
            return false;
    }
    return true;
}

// Reads one BSDL file. On failure `err` says what is missing; a half-read device is not returned.
inline bool parseBsdl(const std::string &text, Device &out, std::string &err)
{
    using namespace detail;
    Device d;
    std::string genericPackage;
    std::map<std::string, std::string> pinMaps;   // lower case name -> value text
    std::vector<std::string> pinMapOrder;
    std::string boundaryText;
    bool haveBoundary = false;

    for (const std::string &rawStmt : splitTop(stripComments(text), ';')) {
        const std::string stmt = trim(rawStmt);
        if (stmt.empty())
            continue;
        const std::string low = lower(stmt);

        if (low.compare(0, 7, "entity ") == 0 && findWord(low, "is") != std::string::npos && d.entity.empty()) {
            // entity NAME is [generic (PHYSICAL_PIN_MAP : string := "X")]
            size_t p = 7;
            while (p < stmt.size() && std::isspace(static_cast<unsigned char>(stmt[p])))
                ++p;
            size_t q = p;
            while (q < stmt.size() && (std::isalnum(static_cast<unsigned char>(stmt[q])) || stmt[q] == '_'))
                ++q;
            d.entity = stmt.substr(p, q - p);
            const size_t g = low.find("generic");
            if (g != std::string::npos) {
                const size_t a = stmt.find(":=", g);
                if (a != std::string::npos)
                    genericPackage = stringsOf(stmt.substr(a));
            }
            continue;
        }

        if (low.compare(0, 4, "port") == 0 && (low.size() == 4 || !std::isalnum(static_cast<unsigned char>(low[4])))) {
            const size_t a = stmt.find('(');
            const size_t b = stmt.rfind(')');
            if (a == std::string::npos || b == std::string::npos || b < a)
                continue;
            for (const std::string &item : splitTop(stmt.substr(a + 1, b - a - 1), ';')) {
                const size_t colon = item.find(':');
                if (colon == std::string::npos)
                    continue;
                const std::string rest = trim(item.substr(colon + 1));
                const std::string restLow = lower(rest);
                Port base;
                const size_t sp = restLow.find_first_of(" \t\r\n");
                base.mode = sp == std::string::npos ? restLow : restLow.substr(0, sp);
                const size_t bv = restLow.find("bit_vector");
                if (bv != std::string::npos) {
                    base.vector = true;
                    const size_t pa = rest.find('(', bv);
                    if (pa != std::string::npos) {
                        const std::string inner = lower(rest.substr(pa + 1));
                        const size_t dn = inner.find("downto");
                        const size_t to = inner.find(" to ");
                        base.left = std::atoi(inner.c_str());
                        if (dn != std::string::npos)
                            base.right = std::atoi(inner.c_str() + dn + 6);
                        else if (to != std::string::npos)
                            base.right = std::atoi(inner.c_str() + to + 4);
                    }
                }
                for (const std::string &n : splitTop(item.substr(0, colon), ',')) {
                    Port p = base;
                    p.name = trim(n);
                    if (!p.name.empty())
                        d.ports[p.name] = p;
                }
            }
            continue;
        }

        if (low.compare(0, 9, "constant ") == 0) {
            const size_t colon = stmt.find(':');
            const size_t assign = stmt.find(":=");
            if (colon == std::string::npos || assign == std::string::npos)
                continue;
            if (low.find("pin_map_string") != std::string::npos) {
                const std::string name = lower(trim(stmt.substr(9, colon - 9)));
                pinMaps[name] = stmt.substr(assign + 2);
                pinMapOrder.push_back(name);
            }
            continue;
        }

        if (low.compare(0, 10, "attribute ") == 0) {
            // attribute NAME of TARGET : entity|signal is VALUE
            size_t p = 10;
            size_t q = p;
            while (q < stmt.size() && (std::isalnum(static_cast<unsigned char>(stmt[q])) || stmt[q] == '_'))
                ++q;
            const std::string name = upper(stmt.substr(p, q - p));
            const size_t colon = stmt.find(':', q);
            if (colon == std::string::npos)
                continue;
            const size_t is = findWord(low, "is", colon);
            if (is == std::string::npos)
                continue;
            const std::string value = trim(stmt.substr(is + 2));

            if (name == "INSTRUCTION_LENGTH") {
                d.irLength = std::atoi(value.c_str());
            } else if (name == "INSTRUCTION_OPCODE") {
                for (const std::string &item : splitTop(stringsOf(value), ',')) {
                    const std::string t = trim(item);
                    const size_t a = t.find('(');
                    const size_t b = t.rfind(')');
                    if (a == std::string::npos || b == std::string::npos || b < a)
                        continue;
                    Instruction ins;
                    ins.name = trim(t.substr(0, a));
                    for (const std::string &code : splitTop(t.substr(a + 1, b - a - 1), ',')) {
                        const std::string c = upper(trim(code));
                        if (!c.empty())
                            ins.opcodes.push_back(c);
                    }
                    if (!ins.name.empty() && !ins.opcodes.empty())
                        d.instructions.push_back(ins);
                }
            } else if (name == "INSTRUCTION_CAPTURE") {
                d.irCapture = upper(stringsOf(value));
            } else if (name == "IDCODE_REGISTER") {
                std::string bits;
                for (const char c : upper(stringsOf(value)))
                    if (c == '0' || c == '1' || c == 'X')
                        bits += c;
                if (bits.size() == 32)
                    d.idcode = bits;
            } else if (name == "BOUNDARY_LENGTH") {
                d.boundaryLength = std::atoi(value.c_str());
            } else if (name == "BOUNDARY_REGISTER") {
                boundaryText = stringsOf(value);
                haveBoundary = true;
            } else if (name == "TAP_SCAN_CLOCK") {
                const size_t a = value.find('(');
                if (a != std::string::npos)
                    d.tckMaxHz = std::strtod(value.c_str() + a + 1, nullptr);
            }
            continue;
        }
    }

    if (d.entity.empty()) {
        err = "no entity";
        return false;
    }
    if (d.irLength <= 0) {
        err = "no INSTRUCTION_LENGTH";
        return false;
    }
    if (d.instructions.empty()) {
        err = "no INSTRUCTION_OPCODE";
        return false;
    }
    if (!haveBoundary) {
        err = "no BOUNDARY_REGISTER";
        return false;
    }

    // boundary register cells
    for (const std::string &item : splitTop(boundaryText, ',')) {
        const std::string t = trim(item);
        if (t.empty())
            continue;
        const size_t a = t.find('(');
        const size_t b = t.rfind(')');
        if (a == std::string::npos || b == std::string::npos || b < a) {
            err = "bad boundary cell: " + t;
            return false;
        }
        Cell c;
        c.index = std::atoi(t.c_str());
        const std::vector<std::string> f = splitTop(t.substr(a + 1, b - a - 1), ',');
        if (f.size() < 4) {
            err = "bad boundary cell: " + t;
            return false;
        }
        c.type = trim(f[0]);
        const std::string port = trim(f[1]);
        if (port != "*")
            splitIndex(port, c.port, c.portIndex);
        c.func = funcOf(trim(f[2]));
        c.safe = bitChar(f[3]);
        if (f.size() >= 7) {
            c.ccell = std::atoi(trim(f[4]).c_str());
            c.disval = bitChar(f[5]);
            c.disrslt = bitChar(f[6]);
        }
        d.cells.push_back(c);
    }
    if (d.boundaryLength <= 0)
        d.boundaryLength = int(d.cells.size());
    if (int(d.cells.size()) != d.boundaryLength) {
        err = "BOUNDARY_LENGTH is " + std::to_string(d.boundaryLength) + ", the register describes "
              + std::to_string(d.cells.size()) + " cells";
        return false;
    }
    // the table is indexed by the cell number: keep it that way
    std::vector<Cell> byIndex(d.cells.size());
    std::vector<bool> seen(d.cells.size(), false);
    for (const Cell &c : d.cells) {
        if (c.index < 0 || size_t(c.index) >= d.cells.size() || seen[size_t(c.index)]) {
            err = "boundary cell numbers are not 0.." + std::to_string(d.cells.size() - 1);
            return false;
        }
        seen[size_t(c.index)] = true;
        byIndex[size_t(c.index)] = c;
    }
    d.cells = byIndex;

    // the pin map of the package named by the generic (or the only one)
    std::string chosen;
    if (!genericPackage.empty() && pinMaps.count(lower(genericPackage)))
        chosen = lower(genericPackage);
    else if (!pinMapOrder.empty())
        chosen = pinMapOrder.front();
    d.package = chosen.empty() ? genericPackage : chosen;
    if (!chosen.empty()) {
        for (const std::string &item : splitTop(stringsOf(pinMaps[chosen]), ',')) {
            const size_t colon = item.find(':');
            if (colon == std::string::npos)
                continue;
            const std::string port = trim(item.substr(0, colon));
            std::string rhs = trim(item.substr(colon + 1));
            if (port.empty() || rhs.empty())
                continue;
            if (rhs[0] == '(') {   // GND:(A5,A15,...): one ball per bit of a vector port
                const size_t close = rhs.rfind(')');
                for (const std::string &b : splitTop(rhs.substr(1, close == std::string::npos ? std::string::npos : close - 1), ',')) {
                    const std::string ball = trim(b);
                    if (!ball.empty())
                        d.pins[port].push_back(ball);
                }
            } else {
                d.pins[port].push_back(rhs);
            }
        }
    }
    // VHDL does not care about the case of names: some files (Gowin) declare the ports in upper case and name them in the
    // boundary register in lower case. The cells take the spelling of the declaration, so that everything else can compare names.
    std::map<std::string, std::string> declared;   // lower case -> the name as declared
    for (const auto &kv : d.ports)
        declared.emplace(lower(kv.first), kv.first);
    for (const auto &kv : d.pins)
        declared.emplace(lower(kv.first), kv.first);
    for (Cell &c : d.cells) {
        if (c.port.empty() || d.ports.count(c.port) || d.pins.count(c.port))
            continue;
        const auto it = declared.find(lower(c.port));
        if (it != declared.end())
            c.port = it->second;
    }
    out = d;
    return true;
}

} // namespace jtag
