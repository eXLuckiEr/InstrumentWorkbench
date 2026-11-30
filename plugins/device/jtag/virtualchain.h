#pragma once
// A software model of a JTAG chain, for tests and for trying the application without hardware. It follows the
// TAP state machine and the registers of 1149.1 as the BSDL files describe them: instruction register (with
// the capture pattern), IDCODE, BYPASS and the boundary register that captures the pins of the model.
//
// The pins are set with setLevel()/setDriven(); the key of a pin is the port name, or "PORT(3)" for a bit of a
// vector port.
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "jtagchain.h"

namespace jtag {

class VirtualDevice
{
public:
    // idcode == 0 and hasId == false: a device without an IDCODE register.
    VirtualDevice(std::shared_ptr<const Device> bsdl, uint32_t idcode, bool hasId = true)
        : m_dev(std::move(bsdl)), m_id(idcode), m_hasId(hasId)
    {
        for (const Cell &c : m_dev->cells)
            if (c.ccell >= 0 && size_t(c.ccell) < m_dev->cells.size())
                m_controlOf[c.ccell] = {key(c), c.disval};
        enterReset();
    }

    void setLevel(const std::string &pin, int level) { m_levels[pin] = level; }
    void setDriven(const std::string &pin, bool driven, int outValue = 0)
    {
        if (driven) {
            m_driven.insert(pin);
            m_out[pin] = outValue;
        } else {
            m_driven.erase(pin);
        }
    }
    const std::string &instruction() const { return m_instruction; }
    const Device &bsdl() const { return *m_dev; }

    // ---- used by VirtualChain
    void enterReset()
    {
        m_instruction = m_hasId ? "IDCODE" : "BYPASS";
    }
    void captureIr()
    {
        const std::string &cap = m_dev->irCapture;
        m_ir.assign(size_t(m_dev->irLength), 0);
        if (int(cap.size()) == m_dev->irLength)
            for (int i = 0; i < m_dev->irLength; ++i)
                m_ir[size_t(i)] = cap[size_t(m_dev->irLength - 1 - i)] == '1' ? 1 : 0;
        else
            m_ir[0] = 1;   // the two bits every instruction register has to capture: ...01
    }
    void updateIr()
    {
        std::string code;
        for (int i = m_dev->irLength - 1; i >= 0; --i)
            code += m_ir[size_t(i)] ? '1' : '0';
        m_instruction = "BYPASS";   // an unknown code selects BYPASS
        for (const Instruction &ins : m_dev->instructions)
            for (const std::string &op : ins.opcodes)
                if (op == code)
                    m_instruction = detail::upper(ins.name);
    }
    void captureDr()
    {
        if (m_instruction == "IDCODE" && m_hasId) {
            m_dr.assign(32, 0);
            for (int b = 0; b < 32; ++b)
                m_dr[size_t(b)] = (m_id >> b) & 1u;
        } else if (m_instruction == "SAMPLE" || m_instruction == "PRELOAD" || m_instruction == "EXTEST") {
            m_dr.assign(m_dev->cells.size(), 0);
            for (const Cell &c : m_dev->cells)
                m_dr[size_t(c.index)] = captureCell(c);
        } else {
            m_dr.assign(1, 0);
        }
    }
    // Update-DR: PRELOAD (and SAMPLE, EXTEST) load the update latches of the boundary register
    void updateDr()
    {
        if ((m_instruction == "SAMPLE" || m_instruction == "PRELOAD" || m_instruction == "EXTEST") && m_dr.size() == m_dev->cells.size())
            m_latch = m_dr;
    }
    // What the model puts on a pin while EXTEST is on: 0 or 1, or -1 when it does not drive it (or EXTEST is off).
    int extestOutput(const std::string &pin) const
    {
        if (m_instruction != "EXTEST" || m_latch.size() != m_dev->cells.size())
            return -1;
        for (const Cell &c : m_dev->cells) {
            if (key(c) != pin)
                continue;
            const bool data = c.func == CellFunc::Output2 || c.func == CellFunc::Output3 || c.func == CellFunc::Bidir;
            if (!data)
                continue;
            if (c.func == CellFunc::Output2)
                return m_latch[size_t(c.index)];
            if (c.ccell < 0 || size_t(c.ccell) >= m_latch.size())
                return -1;
            const int disable = c.disval == '1' ? 1 : 0;
            return m_latch[size_t(c.ccell)] == disable ? -1 : int(m_latch[size_t(c.index)]);
        }
        return -1;
    }
    bool inExtest() const { return m_instruction == "EXTEST"; }
    uint8_t out(bool ir) const { return ir ? m_ir.front() : m_dr.front(); }
    void shift(bool ir, uint8_t in)
    {
        Bits &r = ir ? m_ir : m_dr;
        r.erase(r.begin());
        r.push_back(in);
    }

private:
    static std::string key(const Cell &c)
    {
        return c.portIndex >= 0 ? c.port + "(" + std::to_string(c.portIndex) + ")" : c.port;
    }
    uint8_t captureCell(const Cell &c) const
    {
        auto get = [](const std::map<std::string, int> &m, const std::string &k) {
            const auto it = m.find(k);
            return it == m.end() ? 0 : it->second;
        };
        switch (c.func) {
        case CellFunc::Input:
        case CellFunc::Bidir:
            return uint8_t(get(m_levels, key(c)) & 1);
        case CellFunc::Output2:
        case CellFunc::Output3:
            return uint8_t(get(m_out, key(c)) & 1);
        case CellFunc::Control:
        case CellFunc::ControlR: {
            const auto it = m_controlOf.find(c.index);
            if (it == m_controlOf.end())
                return 1;
            const bool driven = m_driven.count(it->second.first) != 0;
            const int disable = it->second.second == '1' ? 1 : 0;
            return uint8_t(driven ? 1 - disable : disable);
        }
        default:
            return 0;
        }
    }

    std::shared_ptr<const Device> m_dev;
    uint32_t m_id;
    bool m_hasId;
    std::string m_instruction;
    Bits m_ir, m_dr, m_latch;
    std::map<std::string, int> m_levels, m_out;
    std::set<std::string> m_driven;
    std::map<int, std::pair<std::string, char>> m_controlOf;   // control cell -> (pin, value that disables)
};

// Device 0 is the one closest to TDO.
class VirtualChain : public IAdapter
{
public:
    VirtualDevice &add(std::shared_ptr<const Device> bsdl, uint32_t idcode, bool hasId = true)
    {
        m_devs.emplace_back(std::move(bsdl), idcode, hasId);
        return m_devs.back();
    }
    VirtualDevice &device(size_t i) { return m_devs[i]; }
    size_t clocks() const { return m_clocks; }
    void breakTdo(int level) { m_stuck = level; }   // -1: working, 0/1: TDO is stuck (no cable)

    bool shift(const Bits &tms, const Bits &tdi, Bits &tdo, std::string *) override
    {
        tdo.assign(tms.size(), 1);
        for (size_t k = 0; k < tms.size(); ++k) {
            ++m_clocks;
            const bool ir = m_state == TapState::ShiftIR;
            const bool dr = m_state == TapState::ShiftDR;
            if (ir || dr) {
                tdo[k] = m_devs.empty() ? tdi[k] : m_devs.front().out(ir);
                // every device takes the bit that its neighbour on the TDI side puts out
                std::vector<uint8_t> in(m_devs.size());
                for (size_t i = 0; i < m_devs.size(); ++i)
                    in[i] = i + 1 == m_devs.size() ? uint8_t(tdi[k] & 1) : m_devs[i + 1].out(ir);
                for (size_t i = 0; i < m_devs.size(); ++i)
                    m_devs[i].shift(ir, in[i]);
            }
            if (m_stuck >= 0)
                tdo[k] = uint8_t(m_stuck);
            m_state = nextState(m_state, tms[k] != 0);
            switch (m_state) {
            case TapState::Reset:
                for (VirtualDevice &d : m_devs)
                    d.enterReset();
                break;
            case TapState::CaptureIR:
                for (VirtualDevice &d : m_devs)
                    d.captureIr();
                break;
            case TapState::UpdateIR:
                for (VirtualDevice &d : m_devs)
                    d.updateIr();
                break;
            case TapState::CaptureDR:
                for (VirtualDevice &d : m_devs)
                    d.captureDr();
                break;
            case TapState::UpdateDR:
                for (VirtualDevice &d : m_devs)
                    d.updateDr();
                break;
            default:
                break;
            }
        }
        return true;
    }

private:
    std::deque<VirtualDevice> m_devs;   // a deque: the references given out by add() stay valid
    TapState m_state = TapState::Reset;
    size_t m_clocks = 0;
    int m_stuck = -1;
};

} // namespace jtag
