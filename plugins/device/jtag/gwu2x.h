#pragma once
// Gowin GWU2X (USB 33AA:0120) as a JTAG cable, without Qt and without libusb: this file only makes the bytes for the
// chip and reads the answer. Moving the bytes (bulk transfers) is an IGwu2xPipe. The chip is the USB-JTAG/SPI/I2C
// bridge of the Gowin USB cable (PL-U2X-Cable) and of boards that carry it (Chromatic, LilyGo T-FPGA...).
//
// The protocol is not published by Gowin (UG1003 describes only a C library). It is taken from what openFPGALoader
// does with the cable (src/gwu2x_jtag.cpp, Apache-2.0, the work of Gwenhael Goavec-Merou); no code is copied. It has
// not been tried on a real cable yet: docs/gwu2x.md says what to look at first.
//
// Commands go to bulk OUT 0x02, answers come from bulk IN 0x81. A command is [opcode, parameter, data...]:
//   0x20/0x21 [direction, level]   the pins GPIOL0..7 / GPIOH0..7. TCK = GPIOL0, TMS = GPIOL1, TDI = GPIOL2, TDO = GPIOL3
//   0xAB [d] / 0xAC [d - 256]      TCK = 60 MHz / divisor (2..511)
//   0x5B/0x5C [n - 1, v]           n = 1..7 clocks: bits 0..6 of v are TMS, bit 7 is TDI. 0x5C reads TDO as well
//   0x6B/0x6C [n - 1, v]           n = 1..8 clocks with the bits of v on TDI (LSB first), TMS stays as it is
//   0x7B/0x7C [n - 1, bytes...]    n = 1..256 bytes on TDI (LSB first), TMS stays as it is
//   0x8B                           send what the "read" commands have collected: the TDO bits, packed LSB first
// The TDO that a clock reports is the level before its rising edge, as in every IAdapter.
//
// TMS stays at the level of the last command. A shift needs it low: the TAP enters Shift-DR/IR with TMS 0, so it is
// low there. The adapter follows the TAP state to know where TDO matters (Shift-DR/IR): the clocks of the other states
// go as write-only commands and report 1 (what a floating TDO shows and what VirtualChain says). Before the TAP state
// is known (five clocks with TMS 1 have not been seen yet) every clock is read alone.
//
// What was seen to work (openFPGALoader reads IDCODEs with it) is kept: a command that reads whole bytes is sent and
// read back alone; the clocks that are left over (1..7 bits) and the clock that leaves the shift state go together
// and come back in one byte.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "jtagchain.h"

namespace jtag {
namespace gwu2x {

constexpr uint16_t kVid = 0x33AA;
constexpr uint16_t kPid = 0x0120;
constexpr uint8_t kEpOut = 0x02;
constexpr uint8_t kEpIn = 0x81;
constexpr uint8_t kEpStatus = 0x83;   // the cable puts a 4 byte word here when it is asked to send data back
constexpr size_t kBufferSize = 256 + 2 + 1;   // one full TDI command with its header and the readback command
constexpr double kClockHz = 60.0e6;
constexpr double kMinHz = kClockHz / 511.0;
constexpr double kMaxHz = kClockHz / 2.0;

enum : uint8_t {
    kGpioLow = 0x20,
    kGpioHigh = 0x21,
    kTmsWrite = 0x5B,
    kTmsReadWrite = 0x5C,
    kTdiBitsWrite = 0x6B,
    kTdiBitsReadWrite = 0x6C,
    kTdiBytesWrite = 0x7B,
    kTdiBytesReadWrite = 0x7C,
    kReadback = 0x8B,
    kFreqFast = 0xAB,   // the divisor fits in a byte
    kFreqSlow = 0xAC,   // divisor - 256
};

// The pins at the start. What Gowin's own programmer does: TCK, TMS and TDI are outputs, TMS is high.
struct Layout {
    uint8_t lowValue = 0x02;
    uint8_t lowDir = 0x07;
    uint8_t highValue = 0x00;
    uint8_t highDir = 0x00;
};

// The divisor that gives a TCK not above `hz` (the slower one when it does not fit).
inline int divisorFor(double hz)
{
    const double d = std::ceil(kClockHz / std::max(hz, 1.0));
    return int(std::min(511.0, std::max(2.0, d)));
}
inline double frequency(int divisor) { return kClockHz / double(divisor); }
inline std::vector<uint8_t> frequencyCommand(int divisor)
{
    if (divisor < 256)
        return {kFreqFast, uint8_t(divisor)};
    return {kFreqSlow, uint8_t(divisor - 256)};
}

class IGwu2xPipe
{
public:
    virtual ~IGwu2xPipe() = default;
    virtual bool write(const uint8_t *data, size_t size, std::string &err) = 0;
    // Takes the status word of endpoint 0x83 away before the data is read. A pipe may ignore a failure.
    virtual void drainStatus() = 0;
    // Blocks until `size` bytes have arrived; an error after a timeout.
    virtual bool read(uint8_t *data, size_t size, std::string &err) = 0;
};

class Gwu2xAdapter : public IAdapter
{
public:
    explicit Gwu2xAdapter(IGwu2xPipe &pipe, const Layout &layout = Layout())
        : m_pipe(pipe), m_layout(layout), m_pinTms((layout.lowValue >> 1) & 1) {}

    // Sets the pins and the clock. `actualHz` is what the divisor gives.
    bool init(double hz, double *actualHz, std::string &err)
    {
        m_buf.clear();
        m_readBits = 0;
        m_readClocks.clear();
        m_known = false;
        m_ones = 0;
        m_pinTms = (m_layout.lowValue >> 1) & 1;
        m_buf = {kGpioLow, m_layout.lowDir, m_layout.lowValue, kGpioHigh, m_layout.highDir, m_layout.highValue};
        if (!m_pipe.write(m_buf.data(), m_buf.size(), err))
            return false;
        const int divisor = divisorFor(hz);
        m_buf = frequencyCommand(divisor);
        if (!m_pipe.write(m_buf.data(), m_buf.size(), err))
            return false;
        m_buf.clear();
        if (actualHz)
            *actualHz = frequency(divisor);
        return true;
    }

    bool shift(const Bits &tms, const Bits &tdi, Bits &tdo, std::string *error = nullptr) override
    {
        const size_t n = tms.size();
        tdo.assign(n, 1);
        m_tdo = &tdo;
        m_err.clear();
        bool ok = true;
        size_t i = 0;
        while (ok && i < n) {
            if (!m_known)
                ok = readOne(tms, tdi, i, true);
            else if (!inShift(m_state))
                ok = writeOnly(tms, tdi, i);
            else if (!tms[i])
                ok = dataRun(tms, tdi, i);
            else
                ok = readOne(tms, tdi, i, false);
        }
        if (ok)
            ok = flush();
        m_tdo = nullptr;
        if (!ok) {
            m_buf.clear();   // nothing of it is worth sending after an error
            m_readBits = 0;
            m_readClocks.clear();
            if (error)
                *error = m_err;
        }
        return ok;
    }

private:
    static bool inShift(TapState s) { return s == TapState::ShiftDR || s == TapState::ShiftIR; }

    void follow(bool tms)
    {
        m_pinTms = tms;
        if (m_known) {
            m_state = nextState(m_state, tms);
        } else {
            m_ones = tms ? m_ones + 1 : 0;
            if (m_ones >= 5) {   // five clocks with TMS 1 end in Test-Logic-Reset, wherever the TAP was
                m_known = true;
                m_state = TapState::Reset;
            }
        }
    }

    // Up to seven clocks with one TDI level, none of which starts in a shift state (TDO does not matter there).
    bool writeOnly(const Bits &tms, const Bits &tdi, size_t &i)
    {
        TapState s = m_state;
        size_t k = 0;
        uint8_t v = tdi[i] ? 0x80 : 0x00;
        while (k < 7 && i + k < tms.size()) {
            if (k > 0 && (inShift(s) || tdi[i + k] != tdi[i]))
                break;
            if (tms[i + k])
                v |= uint8_t(1u << k);
            s = nextState(s, tms[i + k] != 0);
            ++k;
        }
        const uint8_t cmd[3] = {kTmsWrite, uint8_t(k - 1), v};
        if (!room(sizeof cmd))
            return false;
        m_buf.insert(m_buf.end(), cmd, cmd + sizeof cmd);
        for (size_t m = 0; m < k; ++m)
            follow(tms[i + m] != 0);
        i += k;
        return true;
    }

    // One clock, TMS and TDI as given, TDO read. When the TAP state is not known it goes out alone.
    bool readOne(const Bits &tms, const Bits &tdi, size_t &i, bool alone)
    {
        const uint8_t cmd[3] = {kTmsReadWrite, 0, uint8_t((tdi[i] ? 0x80 : 0x00) | (tms[i] ? 0x01 : 0x00))};
        if (!add(cmd, sizeof cmd, i, 1, false))
            return false;
        follow(tms[i] != 0);
        ++i;
        return alone ? flush() : true;
    }

    // The clocks with TMS 0 that start in a shift state: the TAP stays there, TDI goes out as bytes and bits.
    bool dataRun(const Bits &tms, const Bits &tdi, size_t &i)
    {
        size_t end = i;
        while (end < tms.size() && !tms[end])
            ++end;
        size_t at = i;
        if (m_pinTms) {   // the cable still holds TMS high: this clock goes as a TMS command that puts it low
            if (!readOne(tms, tdi, at, false))
                return false;
        }
        while (end - at >= 8) {
            const size_t bytes = std::min<size_t>((end - at) / 8, 256);
            std::vector<uint8_t> cmd = {kTdiBytesReadWrite, uint8_t(bytes - 1)};
            for (size_t b = 0; b < bytes; ++b)
                cmd.push_back(pack(tdi, at + b * 8, 8));
            if (!add(cmd.data(), cmd.size(), at, int(bytes * 8), true))
                return false;
            at += bytes * 8;
        }
        if (end > at) {
            const size_t bits = end - at;
            const uint8_t cmd[3] = {kTdiBitsReadWrite, uint8_t(bits - 1), pack(tdi, at, bits)};
            if (!add(cmd, sizeof cmd, at, int(bits), false))
                return false;
            at = end;
        }
        i = end;   // the state does not change: TMS stayed 0 in a shift state
        return true;
    }

    static uint8_t pack(const Bits &tdi, size_t from, size_t bits)
    {
        uint8_t v = 0;
        for (size_t k = 0; k < bits; ++k)
            v |= uint8_t((tdi[from + k] ? 1 : 0) << k);
        return v;
    }

    // Makes room for a command that reads nothing. A pending read goes out first: the readback command stands right
    // behind the commands that it belongs to.
    bool room(size_t size)
    {
        if (m_readBits > 0 && !flush())
            return false;
        if (m_buf.size() + size > kBufferSize && !flush())
            return false;
        return true;
    }

    // Puts a command into the buffer that sends back `bits` TDO bits, the answers of the clocks from `first`.
    // Whole bytes are read back alone; the leftover bits (at most eight in all) share one byte.
    bool add(const uint8_t *cmd, size_t size, size_t first, int bits, bool bytes)
    {
        const bool merge = m_readBits > 0 && !m_lastBytes && !bytes && m_readBits + size_t(bits) <= 8;
        if (m_readBits > 0 && !merge && !flush())
            return false;
        if (m_buf.size() + size + 1 > kBufferSize && !flush())
            return false;
        m_buf.insert(m_buf.end(), cmd, cmd + size);
        for (int b = 0; b < bits; ++b)
            m_readClocks.push_back(first + size_t(b));
        m_readBits += size_t(bits);
        m_lastBytes = bytes;
        return true;
    }

    // Sends the buffer and, when something is to be read, asks for it and decodes it.
    bool flush()
    {
        if (m_buf.empty())
            return true;
        if (m_readBits > 0)
            m_buf.push_back(kReadback);
        const bool wrote = m_pipe.write(m_buf.data(), m_buf.size(), m_err);
        m_buf.clear();
        if (!wrote)
            return false;
        if (m_readBits == 0)
            return true;
        m_pipe.drainStatus();
        std::vector<uint8_t> answer((m_readBits + 7) / 8);
        const bool got = m_pipe.read(answer.data(), answer.size(), m_err);
        const std::vector<size_t> clocks = std::move(m_readClocks);
        const size_t bits = m_readBits;
        m_readClocks.clear();
        m_readBits = 0;
        m_lastBytes = false;
        if (!got)
            return false;
        for (size_t b = 0; b < bits; ++b)
            (*m_tdo)[clocks[b]] = uint8_t((answer[b >> 3] >> (b & 7)) & 1);
        return true;
    }

    IGwu2xPipe &m_pipe;
    Layout m_layout;
    std::vector<uint8_t> m_buf;
    std::vector<size_t> m_readClocks;   // the clock of every bit that the cable will send back
    size_t m_readBits = 0;
    bool m_lastBytes = false;
    Bits *m_tdo = nullptr;
    std::string m_err;
    TapState m_state = TapState::Unknown;
    bool m_known = false;
    int m_ones = 0;
    bool m_pinTms;
};

} // namespace gwu2x
} // namespace jtag
