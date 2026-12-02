#pragma once
// UNI-T UT61E+ (and meters of the same family): the message format of the PC link, without Qt, so that it can be
// tested on a host (tools/ut61core_test.cpp).
//
// Message (both directions):
//   AB CD  <len>  <body: len-2 bytes>  <checksum: 2 bytes, big endian>
//   len = the number of bytes after it (body + checksum); checksum = the sum of ALL bytes before it, 16 bits.
// Request for a measurement: body = 5E, i.e. AB CD 03 5E 01 D9 (confirmed on a UT61E+ with a WCH bridge, 1a86:e429).
// Answer (body of 14 bytes in the one captured case, AB CD 10 ... 03 95):
//   [0]      mode                 (see modeInfo(); the codes were read off the dial of a real UT61E+)
//   [1]      range                (only the low 4 bits count, the high ones are 3)
//   [2..8]   the displayed value as 7 ASCII characters, with the decimal point, a sign or a space in front
//   [9..10]  flags                (hold, rel, min/max... the bits are not mapped yet)
//   [11..13] "000" in the captured case (meaning unknown)
// Nothing here guesses what is not known: unknown fields are handed on as raw bytes.
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace ut61 {

constexpr uint8_t kHeader0 = 0xAB;
constexpr uint8_t kHeader1 = 0xCD;
constexpr uint8_t kCmdMeasure = 0x5E;
constexpr size_t kMaxLength = 64;   // anything longer is garbage (the longest known answer is 16)

inline uint16_t checksum(const uint8_t *p, size_t n)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < n; ++i)
        sum += p[i];
    return static_cast<uint16_t>(sum & 0xFFFF);
}

// A request: AB CD len cmd data... checksum.
inline std::vector<uint8_t> buildRequest(uint8_t cmd, const std::vector<uint8_t> &data = {})
{
    std::vector<uint8_t> m = {kHeader0, kHeader1, static_cast<uint8_t>(1 + data.size() + 2), cmd};
    m.insert(m.end(), data.begin(), data.end());
    const uint16_t sum = checksum(m.data(), m.size());
    m.push_back(static_cast<uint8_t>(sum >> 8));
    m.push_back(static_cast<uint8_t>(sum & 0xFF));
    return m;
}

// Cuts the byte stream into whole messages; resynchronises after garbage and after a wrong checksum.
class Scanner
{
public:
    // Appends the bytes and returns the messages that are complete now (each one with header, length and checksum).
    std::vector<std::vector<uint8_t>> feed(const uint8_t *data, size_t n)
    {
        m_buf.insert(m_buf.end(), data, data + n);
        std::vector<std::vector<uint8_t>> out;
        size_t pos = 0;
        while (true) {
            // look for AB CD
            while (pos + 1 < m_buf.size() && !(m_buf[pos] == kHeader0 && m_buf[pos + 1] == kHeader1)) {
                ++pos;
                ++m_dropped;
            }
            if (pos + 1 >= m_buf.size())
                break;                              // no header yet (a lone AB at the end is kept below)
            if (pos + 3 > m_buf.size())
                break;                              // the length byte has not come yet
            const size_t len = m_buf[pos + 2];
            if (len < 3 || len > kMaxLength) {      // not a message: skip this AB and look further
                ++pos;
                ++m_dropped;
                continue;
            }
            const size_t total = 3 + len;
            if (pos + total > m_buf.size())
                break;                              // wait for the rest
            const uint16_t want = static_cast<uint16_t>((m_buf[pos + total - 2] << 8) | m_buf[pos + total - 1]);
            if (checksum(&m_buf[pos], total - 2) != want) {
                ++m_badChecksum;
                ++pos;
                ++m_dropped;
                continue;
            }
            out.emplace_back(m_buf.begin() + static_cast<long>(pos), m_buf.begin() + static_cast<long>(pos + total));
            ++m_messages;
            pos += total;
        }
        // keep what is not consumed: a partial message or a lone header byte at the very end
        if (pos >= m_buf.size())
            m_buf.clear();
        else
            m_buf.erase(m_buf.begin(), m_buf.begin() + static_cast<long>(pos));
        return out;
    }

    void reset() { m_buf.clear(); }
    uint64_t messages() const { return m_messages; }
    uint64_t badChecksum() const { return m_badChecksum; }
    uint64_t droppedBytes() const { return m_dropped; }

private:
    std::vector<uint8_t> m_buf;
    uint64_t m_messages = 0;
    uint64_t m_badChecksum = 0;
    uint64_t m_dropped = 0;
};

struct Reading {
    uint8_t mode = 0;
    uint8_t range = 0;          // low 4 bits of the range byte
    uint8_t rangeRaw = 0;
    std::string text;           // the value as displayed, trimmed: "0.0078", "-12.345", "OL"
    bool numeric = false;       // false: overload or something that is not a number
    double value = 0;           // meaningful when numeric
    uint8_t flags[2] = {0, 0};
    std::vector<uint8_t> tail;  // the bytes after the flags, unmapped
    std::vector<uint8_t> body;  // the whole body, for the raw view
};

// What a mode code means. `name` empty = not known yet. `unit` (UTF-8) is the unit of the displayed digits; empty when
// it is not fixed by the mode: for ohm, capacitance and frequency the prefix (k, M, n, u, m) follows the range, and the
// range byte is not mapped yet, so no unit is claimed (a wrong prefix is worse than none).
struct ModeInfo {
    const char *name;
    const char *unit;
};

#define UT61_MICRO "\xC2\xB5"
inline ModeInfo modeInfo(uint8_t mode)
{
    switch (mode) {
    case 0x00: return {"AC V", "V"};
    case 0x01: return {"AC mV", "mV"};
    case 0x02: return {"DC V", "V"};
    case 0x03: return {"DC mV", "mV"};
    case 0x04: return {"Frequency", ""};
    case 0x05: return {"Duty cycle", "%"};
    case 0x06: return {"Resistance", ""};
    case 0x07: return {"Continuity", ""};
    case 0x08: return {"Diode", "V"};
    case 0x09: return {"Capacitance", ""};
    case 0x0C: return {"DC " UT61_MICRO "A", UT61_MICRO "A"};
    case 0x0D: return {"AC " UT61_MICRO "A", UT61_MICRO "A"};
    case 0x0E: return {"DC mA", "mA"};
    case 0x0F: return {"AC mA", "mA"};
    case 0x10: return {"DC A", "A"};
    case 0x11: return {"AC A", "A"};
    case 0x12: return {"hFE", ""};
    case 0x14: return {"NCV", ""};
    case 0x19: return {"AC+DC V", "V"};
    default: return {"", ""};
    }
}
inline const char *modeName(uint8_t mode) { return modeInfo(mode).name; }

// A value as text: spaces around, a sign, digits with a point. Anything else (OL, ----) is not numeric.
inline bool parseValueText(const std::string &raw, std::string *trimmed, double *value)
{
    size_t b = 0, e = raw.size();
    while (b < e && (raw[b] == ' ' || raw[b] == '\0'))
        ++b;
    while (e > b && (raw[e - 1] == ' ' || raw[e - 1] == '\0'))
        --e;
    *trimmed = raw.substr(b, e - b);
    if (trimmed->empty())
        return false;
    bool digit = false, point = false;
    for (size_t i = 0; i < trimmed->size(); ++i) {
        const char c = (*trimmed)[i];
        if (c >= '0' && c <= '9')
            digit = true;
        else if (c == '.' && !point)
            point = true;
        else if ((c == '-' || c == '+') && i == 0)
            continue;
        else
            return false;
    }
    if (!digit)
        return false;
    *value = std::strtod(trimmed->c_str(), nullptr);
    return true;
}

// One whole message (as the Scanner returns it) -> reading. false: it is not a measurement answer.
inline bool parseMeasurement(const std::vector<uint8_t> &msg, Reading *r)
{
    if (msg.size() < 3 + 2 + 9 || msg[0] != kHeader0 || msg[1] != kHeader1)
        return false;
    const size_t len = msg[2];
    if (3 + len != msg.size())
        return false;
    r->body.assign(msg.begin() + 3, msg.end() - 2);
    if (r->body.size() < 9)
        return false;
    r->mode = r->body[0];
    r->rangeRaw = r->body[1];
    r->range = r->body[1] & 0x0F;
    const std::string raw(r->body.begin() + 2, r->body.begin() + 9);
    r->numeric = parseValueText(raw, &r->text, &r->value);
    if (!r->numeric && r->text.empty())
        r->text = "-";
    r->flags[0] = r->body.size() > 9 ? r->body[9] : 0;
    r->flags[1] = r->body.size() > 10 ? r->body[10] : 0;
    r->tail.assign(r->body.size() > 11 ? r->body.begin() + 11 : r->body.end(), r->body.end());
    return true;
}

inline std::string hex(const std::vector<uint8_t> &v)
{
    static const char *d = "0123456789ABCDEF";
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i)
            s += ' ';
        s += d[v[i] >> 4];
        s += d[v[i] & 15];
    }
    return s;
}

} // namespace ut61
