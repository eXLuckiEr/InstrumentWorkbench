#pragma once
// FTDI MPSSE (FT2232H, FT232H, FT4232H, and the older FT2232C/D) as a JTAG cable, without Qt and without the FTDI
// library: this file only makes the bytes for the chip and reads the answer. Moving the bytes (D2XX, libusb) is an
// IMpssePipe. Tested by tools/jtagcables_test.cpp against a model of the chip that drives the virtual chain.
//
// The pins: TCK = ADBUS0, TDI = ADBUS1, TDO = ADBUS2, TMS = ADBUS3 (what FTDI defines for MPSSE JTAG). The other
// pins (output enables of the level shifters, reset lines...) are set to the values of the layout.
//
// Commands used (FTDI AN108):
//   0x80/0x82 set the low/high byte of the pins     0x86 clock divisor      0x87 send the answer now
//   0x8A/0x97/0x8D/0x85 no divide by 5, no adaptive clock, no 3 phase clock, no loopback (the first three exist only
//   in the H chips, see MpsseChip)
//   0x39 shift bytes (out on the falling edge, in on the rising edge, LSB first), 0x3B the same for 1..8 bits
//   0x6B clock 1..7 bits out on TMS (TDI holds the level of bit 7) and read TDO
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "jtagchain.h"

namespace jtag {

struct MpsseLayout {
    uint8_t lowValue = 0x08;   // TCK 0, TDI 0, TMS 1 (idle high)
    uint8_t lowDir = 0x0B;     // TCK, TDI, TMS are outputs
    uint8_t highValue = 0x00;
    uint8_t highDir = 0x00;
};

// What a plain FTDI cable (and most boards that use the chip only for JTAG) needs.
inline MpsseLayout standardLayout() { return MpsseLayout(); }
// Digilent HS2 / HS3 and the programmers on Digilent boards (the layout of OpenOCD's digilent_hs2.cfg: ADBUS5..7 and
// ACBUS5..6 are outputs that enable the buffers). Not verified here: see the "layout" fields of the connection.
inline MpsseLayout digilentLayout() { return {0xE8, 0xEB, 0x00, 0x60}; }

// Layouts of other known cables and boards: what their initial pin values and directions are (TCK, TDI, TDO, TMS
// stay on ADBUS0..3 for all of them; the rest only drives buffers, LEDs and resets). The values are the ones in the
// cable table of openFPGALoader (Apache-2.0). Channel B of a FT2232 is a separate device of D2XX: choose it in the list.
struct NamedLayout {
    const char *id;     // the value of "layout" in the settings
    const char *name;   // for the user
    MpsseLayout layout;
};
inline const std::vector<NamedLayout> &knownLayouts()
{
    static const std::vector<NamedLayout> list = {
        {"bus_blaster", "Dangerous Prototypes Bus Blaster (channel A)", {0x08, 0x1B, 0x08, 0x0B}},
        {"bus_blaster_b", "Bus Blaster (channel B)", {0x08, 0x0B, 0x08, 0x0B}},
        {"olimex", "Olimex ARM-USB-OCD-H / TINY-H", {0x08, 0x1B, 0x09, 0x0B}},
        {"papilio", "Papilio", {0x08, 0x0B, 0x09, 0x0B}},
        {"tigard", "Tigard (channel B)", {0x08, 0x3B, 0x00, 0x00}},
        {"numato", "Numato (channel B)", {0x08, 0x4B, 0x00, 0x00}},
        {"ecpix5", "ECPIX-5 debug", {0xF8, 0xFB, 0xFF, 0xFF}},
        {"steppenprobe", "Steppenprobe", {0x58, 0xFB, 0x00, 0x99}},
        {"gatemate_evb", "Cologne Chip GateMate EVB", {0x10, 0x1B, 0x00, 0x01}},
        {"gatemate_pgm", "Cologne Chip GateMate programmer", {0x10, 0x9B, 0x14, 0x17}},
    };
    return list;
}
// The layout with this id, or false (the standard and Digilent layouts are not in the list).
inline bool findLayout(const std::string &id, MpsseLayout &out)
{
    for (const NamedLayout &n : knownLayouts())
        if (id == n.id) {
            out = n.layout;
            return true;
        }
    return false;
}

// What the chip is. The FT2232C/D has the MPSSE of the first generation (and so do the microcontrollers that play an
// FT2232C, like the USB-JTAG of Tang boards): its clock is 12 MHz, not 60 MHz, the commands 0x8A, 0x97 and 0x8D do not
// exist there (the chip answers such a byte with 0xFA and the byte, which would then stand in front of the real
// answers), and its buffers are small (what comes back must fit into them before the host reads: 256 bytes is
// well below the 384 of the data sheet). The H chips take everything and keep 4 KB.
struct MpsseChip {
    double baseHz = 60.0e6;
    bool hSeries = true;
    size_t maxAnswer = 4096;
};
inline MpsseChip hSeriesChip() { return MpsseChip(); }
inline MpsseChip cSeriesChip() { return {12.0e6, false, 256}; }

class IMpssePipe
{
public:
    virtual ~IMpssePipe() = default;
    virtual bool write(const uint8_t *data, size_t size, std::string &err) = 0;
    // Blocks until `size` bytes have arrived; an error after a timeout.
    virtual bool read(uint8_t *data, size_t size, std::string &err) = 0;
};

struct MpsseRead {
    int bits = 0;        // how many TDO bits the answer of one command holds
    bool bytes = false;  // byte mode: bits/8 bytes; otherwise one byte with the bits in its upper part
};

inline int mpsseDivisor(double hz, double baseHz = 60.0e6)
{
    const double d = std::round(baseHz / (2.0 * std::max(hz, 1.0))) - 1.0;
    return int(std::min(65535.0, std::max(0.0, d)));
}
inline double mpsseFrequency(int divisor, double baseHz = 60.0e6) { return baseHz / (2.0 * (double(divisor) + 1.0)); }

namespace mpsse {

constexpr size_t kChunkClocks = 4096;   // answers stay far below the 4 KB receive buffer of the chip

// The setup after the chip was put in MPSSE mode (and the 0xAA synchronisation worked).
inline std::vector<uint8_t> initCommands(const MpsseLayout &l, double hz, const MpsseChip &chip = MpsseChip())
{
    const int div = mpsseDivisor(hz, chip.baseHz);
    std::vector<uint8_t> out;
    if (chip.hSeries)
        out = {0x8A, 0x97, 0x8D};   // only the H chips know them; the others would answer 0xFA and the byte
    out.insert(out.end(), {0x85,
                           0x86, uint8_t(div & 0xFF), uint8_t(div >> 8),
                           0x80, l.lowValue, l.lowDir,
                           0x82, l.highValue, l.highDir});
    return out;
}

// The commands for the clocks [first, first + count). `reads` tells how to cut the answer into bits.
inline void encode(const Bits &tms, const Bits &tdi, size_t first, size_t count, const MpsseLayout &l,
                   std::vector<uint8_t> &out, std::vector<MpsseRead> &reads)
{
    const size_t end = first + count;
    size_t i = first;
    while (i < end) {
        if (!tms[i]) {
            size_t j = i;
            while (j < end && !tms[j])
                ++j;
            const size_t run = j - i;
            // TMS stays where the last command left it: put it low (no clock is spent on that)
            out.push_back(0x80);
            out.push_back(uint8_t(l.lowValue & ~0x09));   // TCK low, TMS low
            out.push_back(l.lowDir);
            size_t at = i;
            size_t bytes = run / 8;
            while (bytes > 0) {
                const size_t n = std::min<size_t>(bytes, 65536);
                out.push_back(0x39);
                out.push_back(uint8_t((n - 1) & 0xFF));
                out.push_back(uint8_t((n - 1) >> 8));
                for (size_t b = 0; b < n; ++b) {
                    uint8_t v = 0;
                    for (int k = 0; k < 8; ++k)
                        v |= uint8_t((tdi[at + b * 8 + size_t(k)] ? 1 : 0) << k);
                    out.push_back(v);
                }
                reads.push_back({int(n * 8), true});
                at += n * 8;
                bytes -= n;
            }
            const size_t rest = run % 8;
            if (rest > 0) {
                uint8_t v = 0;
                for (size_t k = 0; k < rest; ++k)
                    v |= uint8_t((tdi[at + k] ? 1 : 0) << k);
                out.push_back(0x3B);
                out.push_back(uint8_t(rest - 1));
                out.push_back(v);
                reads.push_back({int(rest), false});
            }
            i = j;
        } else {
            size_t k = 1;   // up to 7 clocks that share the TDI level
            while (i + k < end && k < 7 && tdi[i + k] == tdi[i])
                ++k;
            uint8_t v = tdi[i] ? 0x80 : 0x00;
            for (size_t m = 0; m < k; ++m)
                if (tms[i + m])
                    v |= uint8_t(1u << m);
            out.push_back(0x6B);
            out.push_back(uint8_t(k - 1));
            out.push_back(v);
            reads.push_back({int(k), false});
            i += k;
        }
    }
    out.push_back(0x87);
}

inline size_t answerSize(const std::vector<MpsseRead> &reads)
{
    size_t n = 0;
    for (const MpsseRead &r : reads)
        n += r.bytes ? size_t(r.bits / 8) : 1;
    return n;
}

inline void decode(const std::vector<MpsseRead> &reads, const uint8_t *data, Bits &tdo)
{
    size_t at = 0;
    for (const MpsseRead &r : reads) {
        if (r.bytes) {
            for (int b = 0; b < r.bits / 8; ++b, ++at)
                for (int k = 0; k < 8; ++k)
                    tdo.push_back((data[at] >> k) & 1);
        } else {
            const uint8_t v = uint8_t(data[at++] >> (8 - r.bits));   // the first bit is the lowest of the upper part
            for (int k = 0; k < r.bits; ++k)
                tdo.push_back((v >> k) & 1);
        }
    }
}

} // namespace mpsse

class MpsseAdapter : public IAdapter
{
public:
    MpsseAdapter(IMpssePipe &pipe, const MpsseLayout &layout, const MpsseChip &chip = MpsseChip())
        : m_pipe(pipe), m_layout(layout), m_chip(chip) {}

    // Synchronises with the chip and sets the clock and the pins. `actualHz` is what the divisor gives.
    bool init(double hz, double *actualHz, std::string &err)
    {
        const uint8_t probe = 0xAA;   // an invalid command: the chip answers 0xFA 0xAA
        uint8_t answer[2] = {0, 0};
        if (!m_pipe.write(&probe, 1, err) || !m_pipe.read(answer, 2, err))
            return false;
        if (answer[0] != 0xFA || answer[1] != 0xAA) {
            err = "the chip does not answer in MPSSE mode (is it an FTDI chip with MPSSE: FT2232H/C/D, FT232H, FT4232H?)";
            return false;
        }
        const std::vector<uint8_t> cmds = mpsse::initCommands(m_layout, hz, m_chip);
        if (actualHz)
            *actualHz = mpsseFrequency(mpsseDivisor(hz, m_chip.baseHz), m_chip.baseHz);
        return m_pipe.write(cmds.data(), cmds.size(), err);
    }

    bool shift(const Bits &tms, const Bits &tdi, Bits &tdo, std::string *error = nullptr) override
    {
        tdo.clear();
        tdo.reserve(tms.size());
        std::string err;
        for (size_t first = 0; first < tms.size();) {
            size_t count = std::min(mpsse::kChunkClocks, tms.size() - first);
            std::vector<uint8_t> out;
            std::vector<MpsseRead> reads;
            for (;;) {   // a chip with a small buffer gets fewer clocks at a time: the answer has to fit into it
                out.clear();
                reads.clear();
                mpsse::encode(tms, tdi, first, count, m_layout, out, reads);
                if (count == 1 || mpsse::answerSize(reads) <= m_chip.maxAnswer)
                    break;
                count = std::max<size_t>(1, count / 2);
            }
            std::vector<uint8_t> answer(mpsse::answerSize(reads));
            if (!m_pipe.write(out.data(), out.size(), err)
                || (!answer.empty() && !m_pipe.read(answer.data(), answer.size(), err))) {
                if (error)
                    *error = err;
                return false;
            }
            mpsse::decode(reads, answer.data(), tdo);
            first += count;
        }
        return true;
    }

private:
    IMpssePipe &m_pipe;
    MpsseLayout m_layout;
    MpsseChip m_chip;
};

} // namespace jtag
