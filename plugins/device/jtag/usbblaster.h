#pragma once
// Altera/Intel USB-Blaster II (the programmer that is built into DE1-SoC, DE10 and many other boards): a Cypress
// FX2LP and a CPLD. Without Qt, tested by tools/jtagcore_test.cpp.
//
// The protocol of the USB-Blaster (the same one the old FTDI based USB-Blaster speaks; the layout of the bytes is the
// one OpenOCD's usb_blaster driver uses):
//   bit-bang byte   bit7 = 0, bit6 READ (the CPLD answers with a byte whose bit0 is TDO), bit5 LED (kept high),
//                   bit4 TDI, bit3 nCS, bit2 nCE (both kept high), bit1 TMS, bit0 TCK.
//                   One clock is two bytes: the pins with TCK low, then the same with TCK high (and READ).
//   byte-shift      a header 0x80 | READ(0x40) | N (N <= 63), then N data bytes that are shifted out on TDI, least
//                   significant bit first, with TMS held at its last value; with READ, N bytes of TDO come back.
//                   A header and its data stay inside one 64 byte USB packet.
//   0x5F            only the USB-Blaster II: "copy the TDO bytes to the endpoint". It is sent before the answer is read.
// The speed of TCK is not set: it follows from how fast the bytes arrive (USB).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "jtagchain.h"

namespace jtag {
namespace blaster {

constexpr uint8_t kIdle = 0x2C;      // LED | nCE | nCS, TCK low, TMS low, TDI low
constexpr uint8_t kTck = 0x01;
constexpr uint8_t kTms = 0x02;
constexpr uint8_t kTdi = 0x10;
constexpr uint8_t kRead = 0x40;
constexpr uint8_t kShift = 0x80;
constexpr uint8_t kCopyTdo = 0x5F;
constexpr size_t kPacket = 64;
constexpr size_t kMinShiftClocks = 16;   // a run of TMS low shorter than this is clocked bit by bit
constexpr size_t kBitBangGroup = 31;     // 31 clocks = 62 bytes + 0x5F: one packet

constexpr uint16_t kVid = 0x09FB;
constexpr uint16_t kPidUninitialized = 0x6010;   // the FX2 waits for its firmware
constexpr uint16_t kPidReady = 0x6810;           // the firmware runs

// The USB side of the cable: bulk OUT and bulk IN of the programmer.
class IBlasterPipe
{
public:
    virtual ~IBlasterPipe() = default;
    virtual bool write(const uint8_t *data, size_t size, std::string &err) = 0;
    // Exactly `size` bytes or false.
    virtual bool read(uint8_t *data, size_t size, std::string &err) = 0;
};

class BlasterAdapter : public IAdapter
{
public:
    BlasterAdapter(IBlasterPipe &pipe, bool copyTdo = true) : m_pipe(pipe), m_copy(copyTdo) {}

    // A full packet of idle bytes: it completes a command that an earlier user of the cable left unfinished
    // (a byte-shift header waits for its data), and clocks nothing (TCK stays low).
    bool init(std::string &err)
    {
        const std::vector<uint8_t> idle(kPacket, kIdle);
        return m_pipe.write(idle.data(), idle.size(), err);
    }

    // The last thing before the cable is let go: all pins low, LED off (what OpenOCD does).
    bool release(std::string &err)
    {
        const uint8_t zero = 0;
        return m_pipe.write(&zero, 1, err);
    }

    bool shift(const Bits &tms, const Bits &tdi, Bits &tdo, std::string *error = nullptr) override
    {
        std::string err;
        const bool ok = run(tms, tdi, tdo, err);
        if (!ok && error)
            *error = err;
        return ok;
    }

private:
    bool run(const Bits &tms, const Bits &tdi, Bits &tdo, std::string &err)
    {
        const size_t n = tms.size();
        if (tdi.size() != n) {
            err = "TMS and TDI have different lengths";
            return false;
        }
        tdo.assign(n, 0);
        std::vector<size_t> zeros(n + 1, 0);   // how many clocks with TMS low start here
        for (size_t i = n; i-- > 0;)
            zeros[i] = tms[i] ? 0 : zeros[i + 1] + 1;
        size_t i = 0;
        while (i < n) {
            if (zeros[i] >= kMinShiftClocks) {
                const size_t bytes = zeros[i] / 8;
                if (!shiftBytes(tdi, i, bytes, tdo, err))
                    return false;
                i += bytes * 8;
                continue;
            }
            size_t count = 0;
            while (i + count < n && count < kBitBangGroup && zeros[i + count] < kMinShiftClocks)
                ++count;
            if (!bitBang(tms, tdi, i, count, tdo, err))
                return false;
            i += count;
        }
        return true;
    }

    bool bitBang(const Bits &tms, const Bits &tdi, size_t at, size_t count, Bits &tdo, std::string &err)
    {
        std::vector<uint8_t> out;
        out.reserve(count * 2 + 1);
        for (size_t j = 0; j < count; ++j) {
            const uint8_t base = uint8_t(kIdle | (tms[at + j] ? kTms : 0) | (tdi[at + j] ? kTdi : 0));
            out.push_back(base);                            // the pins, TCK low
            out.push_back(uint8_t(base | kTck | kRead));    // TCK high: the clock, and TDO is asked for
        }
        if (m_copy)
            out.push_back(kCopyTdo);
        if (!m_pipe.write(out.data(), out.size(), err))
            return false;
        std::vector<uint8_t> in(count);
        if (!m_pipe.read(in.data(), in.size(), err))
            return false;
        for (size_t j = 0; j < count; ++j)
            tdo[at + j] = in[j] & 1;
        return true;
    }

    // `bytes` whole bytes of TDI (TMS stays low), eight clocks each.
    bool shiftBytes(const Bits &tdi, size_t at, size_t bytes, Bits &tdo, std::string &err)
    {
        std::vector<uint8_t> out;
        out.push_back(kIdle);   // TMS low, TCK low, without a clock: the byte-shift keeps this TMS
        size_t done = 0;
        while (done < bytes) {
            const size_t room = kPacket - (out.size() % kPacket);   // header and data stay in one packet
            const size_t chunk = std::min(std::min(room - 1, size_t(63)), bytes - done);
            out.push_back(uint8_t(kShift | kRead | chunk));
            for (size_t b = 0; b < chunk; ++b) {
                uint8_t v = 0;
                for (size_t k = 0; k < 8; ++k)
                    v = uint8_t(v | ((tdi[at + (done + b) * 8 + k] ? 1 : 0) << k));
                out.push_back(v);
            }
            if (m_copy)
                out.push_back(kCopyTdo);
            if (!m_pipe.write(out.data(), out.size(), err))
                return false;
            out.clear();
            std::vector<uint8_t> in(chunk);
            if (!m_pipe.read(in.data(), in.size(), err))
                return false;
            for (size_t b = 0; b < chunk; ++b)
                for (size_t k = 0; k < 8; ++k)
                    tdo[at + (done + b) * 8 + k] = (in[b] >> k) & 1;
            done += chunk;
        }
        return true;
    }

    IBlasterPipe &m_pipe;
    bool m_copy;
};

// ---------------------------------------------------------------- firmware (Intel HEX)

// The firmware of the programmer is an Intel HEX file of the FX2 (Quartus has it: blaster_6810.hex). It is loaded
// into the RAM of the FX2 only (vendor request 0xA0), the same way Quartus and OpenOCD do it on every connection;
// nothing is written to the EEPROM, so the cable is as before after a power cycle.
struct HexSection {
    uint32_t address = 0;
    std::vector<uint8_t> data;
};

constexpr uint32_t kFx2RamSize = 0x4000;   // the program RAM of the FX2LP: 16 KB at 0x0000

inline bool parseIntelHex(const std::string &text, std::vector<HexSection> &out, std::string &err)
{
    out.clear();
    uint32_t base = 0;
    size_t pos = 0;
    int lineNo = 0;
    auto hexval = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        ++lineNo;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;   // Quartus' blaster_6810.hex starts with "# Version = ..." and has commented-out records ("#:...")
        auto fail = [&](const std::string &why) {
            err = "line " + std::to_string(lineNo) + ": " + why;
            return false;
        };
        if (line[0] != ':' || line.size() < 11 || (line.size() - 1) % 2 != 0)
            return fail("not an Intel HEX record");
        std::vector<uint8_t> rec;
        for (size_t i = 1; i + 1 < line.size() + 0; i += 2) {
            const int hi = hexval(line[i]), lo = hexval(line[i + 1]);
            if (hi < 0 || lo < 0)
                return fail("a character that is not hexadecimal");
            rec.push_back(uint8_t(hi * 16 + lo));
        }
        const size_t len = rec[0];
        if (rec.size() != len + 5)
            return fail("the length of the record is wrong");
        uint8_t sum = 0;
        for (uint8_t b : rec)
            sum = uint8_t(sum + b);
        if (sum != 0)
            return fail("the checksum is wrong");
        const uint32_t addr = uint32_t(rec[1]) << 8 | rec[2];
        const uint8_t type = rec[3];
        if (type == 0x00) {
            const uint32_t at = base + addr;
            if (!out.empty() && out.back().address + out.back().data.size() == at) {
                out.back().data.insert(out.back().data.end(), rec.begin() + 4, rec.begin() + 4 + long(len));
            } else {
                HexSection s;
                s.address = at;
                s.data.assign(rec.begin() + 4, rec.begin() + 4 + long(len));
                out.push_back(std::move(s));
            }
        } else if (type == 0x01) {
            return true;
        } else if (type == 0x02 && len == 2) {
            base = (uint32_t(rec[4]) << 8 | rec[5]) << 4;
        } else if (type == 0x04 && len == 2) {
            base = (uint32_t(rec[4]) << 8 | rec[5]) << 16;
        }   // 0x03 and 0x05 (start address) do not matter for a download
    }
    if (out.empty()) {
        err = "the file has no data";
        return false;
    }
    return true;   // no end-of-file record: the data is there, accepted
}

// Refuses a file that writes outside the program RAM of the FX2: such a download could change registers of the chip.
inline bool hexFitsFx2(const std::vector<HexSection> &sections, std::string &err)
{
    for (const HexSection &s : sections) {
        if (uint64_t(s.address) + s.data.size() > kFx2RamSize) {
            err = "the file writes to address 0x" + [&] {
                char b[16];
                snprintf(b, sizeof b, "%X", s.address);
                return std::string(b);
            }() + " which is outside the 16 KB program RAM of the FX2: this is not the firmware of a USB-Blaster II";
            return false;
        }
    }
    return true;
}

} // namespace blaster
} // namespace jtag
