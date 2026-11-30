#pragma once
// JTAG scan chain without Qt: the TAP state machine, an adapter interface (the only thing that has to be written
// for a cable), chain detection by IDCODE, the instruction register check, and reading the boundary register
// (SAMPLE). Tested by tools/jtagcore_test.cpp against a software model of a chain (virtualchain.h).
//
// Order of devices: device 0 is the one CLOSEST TO TDO (its IDCODE is the first one that comes out). Bits that
// go in or out are kept one per element, element 0 is the first bit shifted.
#include <algorithm>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "bsdl.h"

namespace jtag {

using Bits = std::vector<uint8_t>;

// ---------------------------------------------------------------- TAP

enum class TapState {
    Reset, Idle,
    SelectDR, CaptureDR, ShiftDR, Exit1DR, PauseDR, Exit2DR, UpdateDR,
    SelectIR, CaptureIR, ShiftIR, Exit1IR, PauseIR, Exit2IR, UpdateIR,
    Unknown
};

inline TapState nextState(TapState s, bool tms)
{
    using S = TapState;
    switch (s) {
    case S::Reset:      return tms ? S::Reset : S::Idle;
    case S::Idle:       return tms ? S::SelectDR : S::Idle;
    case S::SelectDR:   return tms ? S::SelectIR : S::CaptureDR;
    case S::CaptureDR:  return tms ? S::Exit1DR : S::ShiftDR;
    case S::ShiftDR:    return tms ? S::Exit1DR : S::ShiftDR;
    case S::Exit1DR:    return tms ? S::UpdateDR : S::PauseDR;
    case S::PauseDR:    return tms ? S::Exit2DR : S::PauseDR;
    case S::Exit2DR:    return tms ? S::UpdateDR : S::ShiftDR;
    case S::UpdateDR:   return tms ? S::SelectDR : S::Idle;
    case S::SelectIR:   return tms ? S::Reset : S::CaptureIR;
    case S::CaptureIR:  return tms ? S::Exit1IR : S::ShiftIR;
    case S::ShiftIR:    return tms ? S::Exit1IR : S::ShiftIR;
    case S::Exit1IR:    return tms ? S::UpdateIR : S::PauseIR;
    case S::PauseIR:    return tms ? S::Exit2IR : S::PauseIR;
    case S::Exit2IR:    return tms ? S::UpdateIR : S::ShiftIR;
    case S::UpdateIR:   return tms ? S::SelectDR : S::Idle;
    case S::Unknown:    return S::Unknown;
    }
    return S::Unknown;
}

// The shortest TMS sequence from one state to another (empty if they are the same).
inline Bits tmsPath(TapState from, TapState to)
{
    if (from == to)
        return Bits();
    constexpr int kStates = 16;
    int prev[kStates], via[kStates];
    for (int i = 0; i < kStates; ++i)
        prev[i] = -1;
    std::deque<int> q;
    q.push_back(int(from));
    prev[int(from)] = int(from);
    while (!q.empty()) {
        const int s = q.front();
        q.pop_front();
        for (int tms = 0; tms < 2; ++tms) {
            const int n = int(nextState(TapState(s), tms != 0));
            if (prev[n] < 0) {
                prev[n] = s;
                via[n] = tms;
                q.push_back(n);
            }
        }
    }
    Bits out;
    for (int s = int(to); s != int(from); s = prev[s])
        out.push_back(uint8_t(via[s]));
    std::reverse(out.begin(), out.end());
    return out;
}

// ---------------------------------------------------------------- adapter

// What a cable has to do: clock TCK once for every element, with TMS[i] and TDI[i] applied, and report in tdo[i]
// the level of TDO as it was BEFORE the rising edge of that clock (the bit that the TAP is shifting out at that
// moment). The three vectors have the same length. Return false on a transport error.
class IAdapter
{
public:
    virtual ~IAdapter() = default;
    virtual bool shift(const Bits &tms, const Bits &tdi, Bits &tdo, std::string *error = nullptr) = 0;
};

// ---------------------------------------------------------------- identification

struct IdcodeParts {
    unsigned version = 0, part = 0, manufacturer = 0;
};
inline IdcodeParts splitIdcode(uint32_t id) { return {id >> 28, (id >> 12) & 0xFFFF, (id >> 1) & 0x7FF}; }

inline const char *manufacturerName(unsigned jep)
{
    switch (jep) {
    case 0x049: return "Xilinx";
    case 0x06E: return "Intel (Altera)";
    case 0x021: return "Lattice";
    case 0x23B: return "ARM";
    default: return "";
    }
}

// The ARM debug access port (Zynq PS, Cyclone V HPS...): no boundary register, a 4 bit instruction register.
inline Device makeArmDap()
{
    Device d;
    d.entity = "ARM_DAP";
    d.irLength = 4;
    d.irCapture = "XX01";
    d.instructions = {{"BYPASS", {"1111"}}, {"IDCODE", {"1110"}}, {"ABORT", {"1000"}}, {"DPACC", {"1010"}}, {"APACC", {"1011"}}};
    d.idcode = "XXXXXXXXXXXXXXXX" "XXXXXXXXXXX" "1";   // told apart by the manufacturer only, see BsdlLibrary
    return d;
}

class BsdlLibrary
{
public:
    struct Entry {
        std::shared_ptr<const Device> device;
        std::string source;   // file name
    };

    bool add(const std::string &text, const std::string &source, std::string &err)
    {
        Device d;
        if (!parseBsdl(text, d, err))
            return false;
        m_entries.push_back({std::make_shared<const Device>(d), source});
        return true;
    }
    size_t size() const { return m_entries.size(); }
    const std::vector<Entry> &entries() const { return m_entries; }

    // Every file whose IDCODE pattern fits (several files can: the same die in other packages).
    std::vector<Entry> candidates(uint32_t id) const
    {
        std::vector<Entry> out;
        for (const Entry &e : m_entries)
            if (e.device->matchesIdcode(id))
                out.push_back(e);
        return out;
    }
    // The first fitting file; the ARM debug port is known without a file.
    Entry find(uint32_t id) const
    {
        const std::vector<Entry> c = candidates(id);
        if (!c.empty())
            return c.front();
        if (splitIdcode(id).manufacturer == 0x23B)
            return {std::make_shared<const Device>(makeArmDap()), "built in: ARM DAP"};
        return Entry();
    }

private:
    std::vector<Entry> m_entries;
};

struct ChainDevice {
    bool hasId = false;               // false: a device without IDCODE (it answered with one bit)
    uint32_t idcode = 0;
    std::shared_ptr<const Device> bsdl;
    std::string source;
    int manualIr = 0;                 // the instruction length given by the user when there is no file

    int irLength() const { return bsdl ? bsdl->irLength : manualIr; }
    bool sampleable() const { return bsdl && bsdl->hasBoundary(); }
    int drLength() const { return sampleable() ? bsdl->boundaryLength : 1; }   // length of the register SAMPLE selects
};

// ---------------------------------------------------------------- pins

struct PinDef {
    std::string port;
    int index = -1;
    std::string ball;
    int cellIn = -1;          // the cell that shows the level of the pin
    int cellOut = -1;         // the cell of the output data (output2/output3)
    int cellCtl = -1;         // the control cell of the output
    char disval = 'X';
    bool alwaysDriven = false;
};

struct PinState {
    int level = -1;           // 0 / 1, -1: unknown (no input cell)
    bool driving = false;     // the device drives the pin (the output is enabled)
    int outValue = -1;        // what the core puts on the output (when it is driven)
};

inline std::vector<PinDef> buildPinDefs(const Device &d)
{
    std::vector<PinDef> defs;
    std::vector<int> where(d.cells.size(), -1);   // cell -> definition
    auto find = [&](const Cell &c) -> PinDef & {
        for (PinDef &p : defs)
            if (p.port == c.port && p.index == c.portIndex)
                return p;
        PinDef p;
        p.port = c.port;
        p.index = c.portIndex;
        p.ball = d.ball(c.port, c.portIndex);
        defs.push_back(p);
        return defs.back();
    };
    for (const Cell &c : d.cells) {
        if (c.port.empty())
            continue;
        PinDef &p = find(c);
        switch (c.func) {
        case CellFunc::Input:
            p.cellIn = c.index;
            break;
        case CellFunc::Bidir:
            p.cellIn = c.index;
            p.cellOut = -1;
            p.cellCtl = c.ccell;
            p.disval = c.disval;
            break;
        case CellFunc::Output2:
            p.cellOut = c.index;
            p.alwaysDriven = true;
            break;
        case CellFunc::Output3:
            p.cellOut = c.index;
            p.cellCtl = c.ccell;
            p.disval = c.disval;
            break;
        default:
            break;
        }
    }
    return defs;
}

inline PinState readPin(const PinDef &p, const Bits &cells)
{
    auto bit = [&](int i) { return i >= 0 && size_t(i) < cells.size() ? int(cells[size_t(i)] & 1) : -1; };
    PinState s;
    if (p.alwaysDriven)
        s.driving = true;
    else if (p.cellCtl >= 0 && (p.disval == '0' || p.disval == '1'))
        s.driving = bit(p.cellCtl) != (p.disval == '1' ? 1 : 0);
    s.outValue = bit(p.cellOut);
    s.level = bit(p.cellIn);
    if (s.level < 0 && s.driving)
        s.level = s.outValue;   // an output-only pin: what the device drives is what is there
    return s;
}

// ---------------------------------------------------------------- the chain

struct Detected {
    std::vector<bool> hasId;
    std::vector<uint32_t> id;
    size_t size() const { return id.size(); }
};

class Chain
{
public:
    explicit Chain(IAdapter &adapter) : m_a(adapter) {}

    // TMS high five times: the TAP of every device is in Test-Logic-Reset; then to Run-Test/Idle.
    bool reset(std::string &err)
    {
        const Bits tms = {1, 1, 1, 1, 1, 0};
        Bits tdo;
        if (!run(tms, Bits(tms.size(), 0), tdo, err))
            return false;
        m_state = TapState::Idle;
        m_loaded = false;   // the reset selects IDCODE again
        return true;
    }

    // IDCODEs of all devices: after a reset every device that has an IDCODE register shows it (32 bits that start
    // with 1), a device without one shows its 1 bit bypass register (0).
    bool detect(Detected &out, std::string &err, int maxDevices = 32)
    {
        out = Detected();
        if (!reset(err))
            return false;
        const size_t length = size_t(maxDevices) * 33;
        Bits tdo;
        if (!scan(false, Bits(length, 1), tdo, err))
            return false;
        size_t pos = 0;
        while (pos < length) {
            if (tdo[pos] == 0) {
                out.hasId.push_back(false);
                out.id.push_back(0);
                ++pos;
            } else {
                if (pos + 32 > length)
                    break;
                uint32_t id = 0;
                for (int b = 0; b < 32; ++b)
                    id |= uint32_t(tdo[pos + size_t(b)] & 1) << b;
                if (id == 0xFFFFFFFFu)
                    break;   // what was shifted in comes out: the chain is over
                out.hasId.push_back(true);
                out.id.push_back(id);
                pos += 32;
            }
            if (int(out.id.size()) > maxDevices) {
                err = "TDO is stuck at 0: no cable, no power or no TCK";
                out = Detected();
                return false;
            }
        }
        if (out.id.empty()) {
            err = "no device answered: TDO is stuck at 1 (cable, target power or the voltage of the adapter?)";
            return false;
        }
        return true;
    }

    // The total length of the instruction registers of the chain: flush zeros through it, then ones.
    // The chain is left with all ones in the instruction registers (BYPASS).
    bool measureIr(int &total, std::string &err, int maxBits = 2048)
    {
        total = 0;
        Bits tdi(size_t(maxBits), 0);
        tdi.insert(tdi.end(), size_t(maxBits), 1);
        Bits tdo;
        if (!scan(true, tdi, tdo, err))
            return false;
        for (size_t i = size_t(maxBits); i < tdo.size(); ++i) {
            if (tdo[i]) {
                total = int(i) - maxBits;
                return total > 0 || fail(err, "the instruction register of the chain has no length");
            }
        }
        err = "the instruction registers are longer than " + std::to_string(maxBits) + " bits or TDO is stuck";
        return false;
    }

    // Checks that the instruction lengths of the files add up to the real chain, loads BYPASS everywhere and checks
    // the bits that every instruction register captures (xx01...): the order of the files is right too.
    bool checkIrCapture(const std::vector<ChainDevice> &devs, std::string &err)
    {
        size_t total = 0;
        for (size_t i = 0; i < devs.size(); ++i) {
            if (devs[i].irLength() <= 0)
                return fail(err, "device " + std::to_string(i) + ": the instruction length is unknown");
            total += size_t(devs[i].irLength());
        }
        int measured = 0;
        if (!reset(err) || !measureIr(measured, err, 512))
            return false;
        if (size_t(measured) != total)
            return fail(err, "the instruction registers of the chain are " + std::to_string(measured) + " bits long, the files say "
                             + std::to_string(total) + " (a wrong file, a missing device or a wrong chain order)");
        if (!reset(err))
            return false;
        Bits tdo;
        if (!scan(true, Bits(total, 1), tdo, err))
            return false;
        size_t at = 0;
        for (size_t i = 0; i < devs.size(); ++i) {
            const int n = devs[i].irLength();
            const std::string &cap = devs[i].bsdl ? devs[i].bsdl->irCapture : std::string();
            if (int(cap.size()) == n) {
                for (int b = 0; b < n; ++b) {
                    const char want = cap[size_t(n - 1 - b)];   // the LSB is the first bit out
                    if (want == 'X')
                        continue;
                    if (int(tdo[at + size_t(b)]) != (want == '1' ? 1 : 0))
                        return fail(err, "device " + std::to_string(i) + ": the captured instruction register is not "
                                         "what its file says (wrong file or wrong chain order)");
                }
            }
            at += size_t(n);
        }
        return true;
    }

    // SAMPLE/PRELOAD: one snapshot of all pins of all devices. cells[i] holds the boundary register of device i
    // (cell 0 first); a device without boundary register gives an empty vector.
    // The instruction is loaded once; call forget() when the set of devices changes.
    bool sample(const std::vector<ChainDevice> &devs, std::vector<Bits> &cells, std::string &err)
    {
        cells.clear();
        if (!loadInstruction(devs, false, err))
            return false;
        size_t total = 0;
        for (const ChainDevice &d : devs)
            total += size_t(d.drLength());
        Bits tdo;
        if (!scan(false, Bits(total, 0), tdo, err))
            return false;
        size_t at = 0;
        for (const ChainDevice &d : devs) {
            if (d.sampleable())
                cells.emplace_back(tdo.begin() + long(at), tdo.begin() + long(at) + d.drLength());
            else
                cells.emplace_back();
            at += size_t(d.drLength());
        }
        return true;
    }

    // Loads the instruction of every device: SAMPLE (or PRELOAD) for those with a boundary register, BYPASS for the
    // others. It is separate from sample() so that a repeated read does not load it again.
    bool loadInstruction(const std::vector<ChainDevice> &devs, bool force, std::string &err)
    {
        if (!force && m_loaded)
            return true;
        Bits ir;
        for (size_t i = 0; i < devs.size(); ++i) {
            const ChainDevice &d = devs[i];
            if (d.irLength() <= 0)
                return fail(err, "device " + std::to_string(i) + ": the instruction length is unknown");
            std::string code;
            if (d.sampleable()) {
                code = d.bsdl->opcode("SAMPLE");
                if (code.empty())
                    code = d.bsdl->opcode("PRELOAD");
                if (code.empty())
                    return fail(err, "device " + std::to_string(i) + " has neither SAMPLE nor PRELOAD");
            } else if (d.bsdl && d.bsdl->hasInstruction("BYPASS")) {
                code = d.bsdl->opcode("BYPASS");
            } else {
                code = std::string(size_t(d.irLength()), '1');
            }
            for (int b = 0; b < d.irLength(); ++b)   // the LSB goes first
                ir.push_back(code[size_t(code.size() - 1 - size_t(b))] == '1' ? 1 : 0);
        }
        Bits tdo;
        if (!reset(err) || !scan(true, ir, tdo, err))
            return false;
        m_loaded = true;
        return true;
    }

    // One scan of the instruction or data register, from Run-Test/Idle back to Run-Test/Idle (through Update).
    bool scan(bool ir, const Bits &tdi, Bits &tdo, std::string &err)
    {
        tdo.clear();
        if (tdi.empty())
            return true;
        if (m_state == TapState::Unknown && !reset(err))
            return false;
        if (m_state != TapState::Idle) {
            Bits tms = tmsPath(m_state, TapState::Idle);
            Bits dummy;
            if (!run(tms, Bits(tms.size(), 0), dummy, err))
                return false;
            m_state = TapState::Idle;
        }
        Bits tms = tmsPath(TapState::Idle, ir ? TapState::ShiftIR : TapState::ShiftDR);
        const size_t lead = tms.size();
        Bits data(lead, 0);
        for (size_t i = 0; i < tdi.size(); ++i) {
            tms.push_back(i + 1 == tdi.size() ? 1 : 0);   // the last bit leaves Shift
            data.push_back(tdi[i] ? 1 : 0);
        }
        tms.push_back(1);   // Exit1 -> Update
        data.push_back(1);
        tms.push_back(0);   // Update -> Run-Test/Idle
        data.push_back(1);
        Bits all;
        if (!run(tms, data, all, err))
            return false;
        tdo.assign(all.begin() + long(lead), all.begin() + long(lead + tdi.size()));
        m_state = TapState::Idle;
        if (ir)
            m_loaded = false;   // another instruction was written (loadInstruction() sets the flag again)
        return true;
    }

    // Forget what the chain holds (after another program used the cable, for example).
    void forget() { m_state = TapState::Unknown; m_loaded = false; }

private:
    static bool fail(std::string &err, const std::string &msg)
    {
        err = msg;
        return false;
    }

    bool run(const Bits &tms, const Bits &tdi, Bits &tdo, std::string &err)
    {
        std::string e;
        if (!m_a.shift(tms, tdi, tdo, &e)) {
            err = e.empty() ? std::string("the adapter failed") : e;
            m_state = TapState::Unknown;
            m_loaded = false;
            return false;
        }
        if (tdo.size() != tms.size()) {
            err = "the adapter returned a wrong number of bits";
            m_state = TapState::Unknown;
            return false;
        }
        return true;
    }

    IAdapter &m_a;
    TapState m_state = TapState::Unknown;
    bool m_loaded = false;          // the SAMPLE instruction is in place
};

} // namespace jtag
