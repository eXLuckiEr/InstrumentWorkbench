#pragma once
// Modbus without Qt: requests and replies, value formats, grouping of reads, the two framings (TCP and RTU) as
// stream parsers, and a model of a slave for tests and for a simulator. Everything works on std::vector<uint8_t>, so
// the test (tools/modbuscore_test.cpp) builds with a plain g++.
//
// A "message" in this file is [unit][function][data...]: the PDU of the specification with the unit (slave) address
// in front. The framing (MBAP header for TCP, CRC16 for RTU) is added and removed around it.
//
// Written from the public specification "Modbus Application Protocol V1.1b3" and "Modbus over serial line V1.02".
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace iwp {
namespace modbus {

using Bytes = std::vector<uint8_t>;

enum Function : uint8_t {
    ReadCoils = 1,
    ReadDiscreteInputs = 2,
    ReadHoldingRegisters = 3,
    ReadInputRegisters = 4,
    WriteSingleCoil = 5,
    WriteSingleRegister = 6,
    WriteMultipleCoils = 15,
    WriteMultipleRegisters = 16,
    MaskWriteRegister = 22,
    ReadWriteRegisters = 23,
};

enum ExceptionCode : uint8_t {
    IllegalFunction = 1,
    IllegalDataAddress = 2,
    IllegalDataValue = 3,
    ServerDeviceFailure = 4,
    Acknowledge = 5,
    ServerDeviceBusy = 6,
    GatewayPathUnavailable = 10,
    GatewayTargetNoResponse = 11,
};

inline const char *exceptionText(uint8_t code)
{
    switch (code) {
    case IllegalFunction: return "illegal function";
    case IllegalDataAddress: return "illegal data address";
    case IllegalDataValue: return "illegal data value";
    case ServerDeviceFailure: return "server device failure";
    case Acknowledge: return "acknowledge";
    case ServerDeviceBusy: return "server device busy";
    case GatewayPathUnavailable: return "gateway path unavailable";
    case GatewayTargetNoResponse: return "gateway target failed to respond";
    default: return "unknown exception";
    }
}

// Limits of one request (from the specification, they keep the reply inside 256 bytes of the serial line).
constexpr int kMaxReadRegisters = 125;
constexpr int kMaxReadBits = 2000;
constexpr int kMaxWriteRegisters = 123;
constexpr int kMaxWriteBits = 1968;

// CRC-16/MODBUS: polynomial 0xA001 (reflected), start 0xFFFF. On the line the low byte goes first.
inline uint16_t crc16(const uint8_t *data, size_t size)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k)
            crc = (crc & 1) ? uint16_t((crc >> 1) ^ 0xA001) : uint16_t(crc >> 1);
    }
    return crc;
}

inline void put16(Bytes &b, uint16_t v)
{
    b.push_back(uint8_t(v >> 8));
    b.push_back(uint8_t(v & 0xFF));
}
inline uint16_t get16(const uint8_t *p) { return uint16_t((p[0] << 8) | p[1]); }

// ------------------------------------------------------------------------------------------------ requests

// The builders return an empty message when an argument is outside what a request can carry.
inline Bytes readRequest(uint8_t unit, uint8_t function, uint16_t address, uint16_t quantity)
{
    const bool bits = function == ReadCoils || function == ReadDiscreteInputs;
    const bool regs = function == ReadHoldingRegisters || function == ReadInputRegisters;
    if (!bits && !regs)
        return {};
    if (quantity < 1 || quantity > (bits ? kMaxReadBits : kMaxReadRegisters))
        return {};
    if (uint32_t(address) + quantity > 0x10000)
        return {};
    Bytes m{unit, function};
    put16(m, address);
    put16(m, quantity);
    return m;
}

inline Bytes writeSingleCoil(uint8_t unit, uint16_t address, bool on)
{
    Bytes m{unit, WriteSingleCoil};
    put16(m, address);
    put16(m, on ? 0xFF00 : 0x0000);
    return m;
}

inline Bytes writeSingleRegister(uint8_t unit, uint16_t address, uint16_t value)
{
    Bytes m{unit, WriteSingleRegister};
    put16(m, address);
    put16(m, value);
    return m;
}

inline Bytes writeCoils(uint8_t unit, uint16_t address, const std::vector<uint8_t> &bits)
{
    if (bits.empty() || bits.size() > size_t(kMaxWriteBits) || uint32_t(address) + bits.size() > 0x10000)
        return {};
    Bytes m{unit, WriteMultipleCoils};
    put16(m, address);
    put16(m, uint16_t(bits.size()));
    m.push_back(uint8_t((bits.size() + 7) / 8));
    for (size_t i = 0; i < bits.size(); i += 8) {
        uint8_t v = 0;
        for (size_t k = 0; k < 8 && i + k < bits.size(); ++k)
            v |= uint8_t((bits[i + k] ? 1 : 0) << k);
        m.push_back(v);
    }
    return m;
}

inline Bytes writeRegisters(uint8_t unit, uint16_t address, const std::vector<uint16_t> &values)
{
    if (values.empty() || values.size() > size_t(kMaxWriteRegisters) || uint32_t(address) + values.size() > 0x10000)
        return {};
    Bytes m{unit, WriteMultipleRegisters};
    put16(m, address);
    put16(m, uint16_t(values.size()));
    m.push_back(uint8_t(values.size() * 2));
    for (uint16_t v : values)
        put16(m, v);
    return m;
}

// Register = (register & and) | (or & ~and)
inline Bytes maskWriteRegister(uint8_t unit, uint16_t address, uint16_t andMask, uint16_t orMask)
{
    Bytes m{unit, MaskWriteRegister};
    put16(m, address);
    put16(m, andMask);
    put16(m, orMask);
    return m;
}

inline bool isWrite(uint8_t function)
{
    return function == WriteSingleCoil || function == WriteSingleRegister || function == WriteMultipleCoils
           || function == WriteMultipleRegisters || function == MaskWriteRegister || function == ReadWriteRegisters;
}

// ------------------------------------------------------------------------------------------------ replies

struct Reply {
    bool ok = false;
    uint8_t exception = 0;          // not 0: the slave answered with this exception code
    std::string error;              // what is wrong, for the log
    std::vector<uint16_t> registers;   // read registers (functions 3, 4, 23)
    std::vector<uint8_t> bits;         // read bits, one 0/1 per element (functions 1, 2)
};

// Checks the reply against the request it answers and extracts the data.
inline Reply parseReply(const Bytes &request, const Bytes &response)
{
    Reply r;
    auto bad = [&r](const std::string &text) {
        r.ok = false;
        r.error = text;
        return r;
    };
    if (request.size() < 2)
        return bad("empty request");
    if (response.size() < 2)
        return bad("the reply is too short");
    if (response[0] != request[0])
        return bad("the reply comes from another unit");
    const uint8_t fn = request[1];
    if (response[1] == uint8_t(fn | 0x80)) {
        if (response.size() != 3)
            return bad("bad length of an exception reply");
        r.exception = response[2];
        return bad(std::string("exception ") + std::to_string(int(response[2])) + ": " + exceptionText(response[2]));
    }
    if (response[1] != fn)
        return bad("the reply is for another function");

    switch (fn) {
    case ReadCoils:
    case ReadDiscreteInputs: {
        if (request.size() != 6)
            return bad("bad request");
        const int quantity = get16(&request[4]);
        const size_t bytes = size_t((quantity + 7) / 8);
        if (response.size() != 3 + bytes || response[2] != bytes)
            return bad("bad length of the data in the reply");
        for (int i = 0; i < quantity; ++i)
            r.bits.push_back((response[3 + i / 8] >> (i % 8)) & 1);
        break;
    }
    case ReadHoldingRegisters:
    case ReadInputRegisters:
    case ReadWriteRegisters: {
        const int quantity = fn == ReadWriteRegisters ? (request.size() >= 6 ? get16(&request[4]) : 0) : (request.size() == 6 ? get16(&request[4]) : 0);
        if (quantity < 1)
            return bad("bad request");
        if (response.size() != size_t(3 + quantity * 2) || response[2] != quantity * 2)
            return bad("bad length of the data in the reply");
        for (int i = 0; i < quantity; ++i)
            r.registers.push_back(get16(&response[3 + i * 2]));
        break;
    }
    case WriteSingleCoil:
    case WriteSingleRegister:
    case WriteMultipleCoils:
    case WriteMultipleRegisters:
        // the reply repeats address and value (single) or address and quantity (multiple)
        if (response.size() != 6 || request.size() < 6 || std::memcmp(&response[2], &request[2], 4) != 0)
            return bad("the reply does not repeat the request");
        break;
    case MaskWriteRegister:
        if (response.size() != 8 || request.size() != 8 || std::memcmp(&response[2], &request[2], 6) != 0)
            return bad("the reply does not repeat the request");
        break;
    default:
        return bad("unknown function");
    }
    r.ok = true;
    return r;
}

// ------------------------------------------------------------------------------------------------ values

// How a value lies in registers. The names are the ones of the field: devices differ, so both orders are settings.
enum class Format { U16, S16, U32, S32, F32, U64, S64, F64 };

struct Order {
    bool lowWordFirst = false;   // 32/64 bit values: the least significant register comes first
    bool byteSwap = false;       // the two bytes inside a register are swapped
};

inline int formatWords(Format f)
{
    switch (f) {
    case Format::U16:
    case Format::S16: return 1;
    case Format::U32:
    case Format::S32:
    case Format::F32: return 2;
    default: return 4;
    }
}

inline Format formatFromName(const std::string &name, bool *ok = nullptr)
{
    static const std::pair<const char *, Format> names[] = {
        {"u16", Format::U16}, {"s16", Format::S16}, {"u32", Format::U32}, {"s32", Format::S32},
        {"f32", Format::F32}, {"u64", Format::U64}, {"s64", Format::S64}, {"f64", Format::F64}};
    for (const auto &n : names)
        if (name == n.first) {
            if (ok)
                *ok = true;
            return n.second;
        }
    if (ok)
        *ok = false;
    return Format::U16;
}

inline const char *formatName(Format f)
{
    switch (f) {
    case Format::U16: return "u16";
    case Format::S16: return "s16";
    case Format::U32: return "u32";
    case Format::S32: return "s32";
    case Format::F32: return "f32";
    case Format::U64: return "u64";
    case Format::S64: return "s64";
    default: return "f64";
    }
}

// Registers -> number. 64 bit integers above 2^53 lose precision (the result is a double).
inline bool decodeValue(Format f, const uint16_t *regs, size_t available, Order order, double &out)
{
    const int n = formatWords(f);
    if (available < size_t(n))
        return false;
    uint64_t raw = 0;
    for (int i = 0; i < n; ++i) {
        uint16_t w = regs[order.lowWordFirst ? n - 1 - i : i];
        if (order.byteSwap)
            w = uint16_t((w << 8) | (w >> 8));
        raw = (raw << 16) | w;
    }
    switch (f) {
    case Format::U16:
    case Format::U32:
    case Format::U64: out = double(raw); break;
    case Format::S16: out = double(int16_t(raw)); break;
    case Format::S32: out = double(int32_t(raw)); break;
    case Format::S64: out = double(int64_t(raw)); break;
    case Format::F32: {
        const uint32_t u = uint32_t(raw);
        float x;
        std::memcpy(&x, &u, 4);
        out = double(x);
        break;
    }
    case Format::F64: {
        double x;
        std::memcpy(&x, &raw, 8);
        out = x;
        break;
    }
    }
    return true;
}

// Number -> registers. False when the value does not fit the format (out of range, not a number for an integer).
inline bool encodeValue(Format f, double value, Order order, std::vector<uint16_t> &out)
{
    const int n = formatWords(f);
    uint64_t raw = 0;
    auto integer = [&](double lo, double hi) { return std::isfinite(value) && value >= lo && value <= hi; };
    switch (f) {
    case Format::U16:
        if (!integer(0, 65535)) return false;
        raw = uint64_t(std::llround(value));
        break;
    case Format::S16:
        if (!integer(-32768, 32767)) return false;
        raw = uint16_t(int16_t(std::llround(value)));
        break;
    case Format::U32:
        if (!integer(0, 4294967295.0)) return false;
        raw = uint64_t(std::llround(value));
        break;
    case Format::S32:
        if (!integer(-2147483648.0, 2147483647.0)) return false;
        raw = uint32_t(int32_t(std::llround(value)));
        break;
    case Format::U64:
        if (!integer(0, 18446744073709551615.0 * 0.999999)) return false;
        raw = uint64_t(value);
        break;
    case Format::S64:
        if (!integer(-9223372036854775808.0, 9223372036854775807.0 * 0.999999)) return false;
        raw = uint64_t(int64_t(value));
        break;
    case Format::F32: {
        const float x = float(value);
        uint32_t u;
        std::memcpy(&u, &x, 4);
        raw = u;
        break;
    }
    case Format::F64: std::memcpy(&raw, &value, 8); break;
    }
    out.clear();
    for (int i = 0; i < n; ++i) {
        uint16_t w = uint16_t(raw >> (16 * (n - 1 - i)));
        if (order.byteSwap)
            w = uint16_t((w << 8) | (w >> 8));
        out.push_back(w);
    }
    if (order.lowWordFirst)
        std::reverse(out.begin(), out.end());
    return true;
}

// ------------------------------------------------------------------------------------------------ polling

struct Span {
    uint16_t address = 0;
    uint16_t count = 0;
};

// The values that must be read (address, count) -> as few requests as possible. Neighbours closer than `maxGap`
// registers share a request (the gap is read and thrown away), a request never exceeds `maxCount` registers.
inline std::vector<Span> groupSpans(std::vector<Span> wanted, int maxGap, int maxCount)
{
    std::sort(wanted.begin(), wanted.end(), [](const Span &a, const Span &b) { return a.address < b.address; });
    std::vector<Span> out;
    for (const Span &s : wanted) {
        if (s.count == 0)
            continue;
        if (!out.empty()) {
            Span &last = out.back();
            const int end = last.address + last.count;
            const int newEnd = std::max(end, s.address + s.count);
            if (s.address - end <= maxGap && newEnd - last.address <= maxCount) {
                last.count = uint16_t(newEnd - last.address);
                continue;
            }
        }
        out.push_back(s);
    }
    return out;
}

// ------------------------------------------------------------------------------------------------ framing: TCP

// Modbus TCP: [transaction id][protocol id = 0][length][unit][function][data]; no CRC (TCP has its own).
// One request is in flight: the framer remembers its transaction id and passes only the matching reply on.
class TcpFramer {
public:
    // message = [unit][function][data] -> bytes for the socket
    Bytes encode(const Bytes &message)
    {
        m_tid = uint16_t(m_tid + 1);
        m_waiting = true;
        Bytes b;
        put16(b, m_tid);
        put16(b, 0);
        put16(b, uint16_t(message.size()));
        b.insert(b.end(), message.begin(), message.end());
        return b;
    }

    // Received bytes in; the messages that answer the last request out (without the header).
    std::vector<Bytes> feed(const uint8_t *data, size_t size)
    {
        m_buffer.insert(m_buffer.end(), data, data + size);
        std::vector<Bytes> out;
        size_t pos = 0;
        while (m_buffer.size() - pos >= 8) {
            const uint8_t *p = &m_buffer[pos];
            const uint16_t protocol = get16(p + 2);
            const uint16_t length = get16(p + 4);   // unit + PDU
            if (protocol != 0 || length < 2 || length > 254) {   // not a header: lost bytes, find the next one
                ++pos;
                ++m_dropped;
                continue;
            }
            if (m_buffer.size() - pos < size_t(6 + length))
                break;
            const uint16_t tid = get16(p);
            if (m_waiting && tid == m_tid) {
                out.emplace_back(p + 6, p + 6 + length);
                m_waiting = false;
            } else {
                ++m_stale;   // a late reply to a request that has timed out
            }
            pos += size_t(6 + length);
        }
        m_buffer.erase(m_buffer.begin(), m_buffer.begin() + std::ptrdiff_t(pos));
        return out;
    }

    void reset()
    {
        m_buffer.clear();
        m_waiting = false;
    }
    uint64_t dropped() const { return m_dropped; }
    uint64_t stale() const { return m_stale; }
    uint16_t lastTransaction() const { return m_tid; }

private:
    Bytes m_buffer;
    uint16_t m_tid = 0;
    bool m_waiting = false;
    uint64_t m_dropped = 0;
    uint64_t m_stale = 0;
};

// ------------------------------------------------------------------------------------------------ framing: RTU

// The length of the whole reply frame (unit, function, data, CRC) that starts with these bytes: 0 = more bytes are
// needed to tell, -1 = it cannot be a reply.
inline int rtuReplyLength(const uint8_t *d, size_t n)
{
    if (n < 2)
        return 0;
    const uint8_t fn = d[1];
    if (fn & 0x80)
        return 5;
    switch (fn) {
    case ReadCoils:
    case ReadDiscreteInputs:
    case ReadHoldingRegisters:
    case ReadInputRegisters:
    case ReadWriteRegisters:
        return n < 3 ? 0 : 3 + d[2] + 2;
    case WriteSingleCoil:
    case WriteSingleRegister:
    case WriteMultipleCoils:
    case WriteMultipleRegisters:
        return 8;
    case MaskWriteRegister:
        return 10;
    default:
        return -1;
    }
}

// Modbus RTU: [unit][function][data][CRC low][CRC high]. The end of a frame is not found by silence on the line
// (a PC cannot measure 3.5 characters through a USB adapter) but from the function code, which says how long the
// reply is; the CRC confirms it. After garbage the parser moves byte by byte until a frame with a good CRC.
class RtuFramer {
public:
    Bytes encode(const Bytes &message)
    {
        m_buffer.clear();   // the line is idle when a request goes out (RS-485 is half duplex): what is left is garbage
        m_request = message;
        m_waiting = true;
        m_echoDone = false;
        Bytes b = message;
        const uint16_t crc = crc16(b.data(), b.size());
        b.push_back(uint8_t(crc & 0xFF));
        b.push_back(uint8_t(crc >> 8));
        m_wire = b;
        return b;
    }

    // Some RS-485 adapters hear their own transmission and hand it back. The copy of the request at the start
    // of the received bytes is dropped when this is on.
    void setEcho(bool echo) { m_echo = echo; }

    std::vector<Bytes> feed(const uint8_t *data, size_t size)
    {
        m_buffer.insert(m_buffer.end(), data, data + size);
        std::vector<Bytes> out;
        for (;;) {
            if (m_buffer.empty())
                break;
            if (m_echo && m_waiting && !m_wire.empty() && !m_echoDone) {
                const size_t n = std::min(m_buffer.size(), m_wire.size());
                if (std::equal(m_buffer.begin(), m_buffer.begin() + std::ptrdiff_t(n), m_wire.begin())) {
                    if (n < m_wire.size())
                        break;   // the copy is not complete yet
                    m_buffer.erase(m_buffer.begin(), m_buffer.begin() + std::ptrdiff_t(n));
                    m_echoDone = true;
                    continue;
                }
                m_echoDone = true;   // the bytes are not an echo of the request
            }
            const int len = rtuReplyLength(m_buffer.data(), m_buffer.size());
            if (len == 0)
                break;
            if (len < 0) {
                m_buffer.erase(m_buffer.begin());
                ++m_dropped;
                continue;
            }
            if (m_buffer.size() < size_t(len))
                break;
            const uint16_t crc = crc16(m_buffer.data(), size_t(len) - 2);
            const uint16_t got = uint16_t(m_buffer[size_t(len) - 2] | (m_buffer[size_t(len) - 1] << 8));
            if (crc != got) {
                m_buffer.erase(m_buffer.begin());
                ++m_crcErrors;
                continue;
            }
            Bytes frame(m_buffer.begin(), m_buffer.begin() + (len - 2));
            m_buffer.erase(m_buffer.begin(), m_buffer.begin() + len);
            const bool mine = m_waiting && frame.size() >= 2 && m_request.size() >= 2 && frame[0] == m_request[0]
                              && (frame[1] & 0x7F) == m_request[1];
            if (mine) {
                out.push_back(frame);
                m_waiting = false;
            } else {
                ++m_stale;   // a valid frame of another unit or function: not the answer to the request
            }
        }
        return out;
    }

    void reset()
    {
        m_buffer.clear();
        m_waiting = false;
        m_echoDone = false;
    }
    uint64_t dropped() const { return m_dropped; }
    uint64_t crcErrors() const { return m_crcErrors; }
    uint64_t stale() const { return m_stale; }

private:
    Bytes m_buffer, m_request, m_wire;
    bool m_waiting = false, m_echo = false, m_echoDone = false;
    uint64_t m_dropped = 0, m_crcErrors = 0, m_stale = 0;
};

// ------------------------------------------------------------------------------------------------ a slave (model)

// A slave with tables of coils, discrete inputs, holding and input registers. For tests of the core and for a
// simulator that stands in for a PLC. Addresses that are not "defined" answer with exception 2.
class SlaveModel {
public:
    explicit SlaveModel(uint8_t unit = 1) : m_unit(unit) {}

    uint8_t unit() const { return m_unit; }
    std::map<uint16_t, uint16_t> holding, input;
    std::map<uint16_t, uint8_t> coils, discrete;
    int requests = 0;
    // fails the next requests with this exception (0 = none), for testing the error handling
    uint8_t forceException = 0;

    // A message [unit][function][data] -> the reply message, or empty when the request is for another unit.
    Bytes handle(const Bytes &m)
    {
        if (m.size() < 2 || m[0] != m_unit)
            return {};
        ++requests;
        const uint8_t fn = m[1];
        if (forceException)
            return error(fn, forceException);
        switch (fn) {
        case ReadCoils: return readBits(m, coils);
        case ReadDiscreteInputs: return readBits(m, discrete);
        case ReadHoldingRegisters: return readRegs(m, holding);
        case ReadInputRegisters: return readRegs(m, input);
        case WriteSingleCoil: {
            if (m.size() != 6) return error(fn, IllegalDataValue);
            const uint16_t v = get16(&m[4]);
            if (v != 0x0000 && v != 0xFF00) return error(fn, IllegalDataValue);
            auto it = coils.find(get16(&m[2]));
            if (it == coils.end()) return error(fn, IllegalDataAddress);
            it->second = v ? 1 : 0;
            return m;
        }
        case WriteSingleRegister: {
            if (m.size() != 6) return error(fn, IllegalDataValue);
            auto it = holding.find(get16(&m[2]));
            if (it == holding.end()) return error(fn, IllegalDataAddress);
            it->second = get16(&m[4]);
            return m;
        }
        case WriteMultipleCoils: {
            if (m.size() < 7) return error(fn, IllegalDataValue);
            const int addr = get16(&m[2]), qty = get16(&m[4]);
            if (qty < 1 || qty > kMaxWriteBits || m[6] != (qty + 7) / 8 || m.size() != size_t(7 + m[6]))
                return error(fn, IllegalDataValue);
            for (int i = 0; i < qty; ++i)
                if (!coils.count(uint16_t(addr + i))) return error(fn, IllegalDataAddress);
            for (int i = 0; i < qty; ++i)
                coils[uint16_t(addr + i)] = (m[7 + i / 8] >> (i % 8)) & 1;
            return Bytes(m.begin(), m.begin() + 6);
        }
        case WriteMultipleRegisters: {
            if (m.size() < 7) return error(fn, IllegalDataValue);
            const int addr = get16(&m[2]), qty = get16(&m[4]);
            if (qty < 1 || qty > kMaxWriteRegisters || m[6] != qty * 2 || m.size() != size_t(7 + qty * 2))
                return error(fn, IllegalDataValue);
            for (int i = 0; i < qty; ++i)
                if (!holding.count(uint16_t(addr + i))) return error(fn, IllegalDataAddress);
            for (int i = 0; i < qty; ++i)
                holding[uint16_t(addr + i)] = get16(&m[7 + i * 2]);
            return Bytes(m.begin(), m.begin() + 6);
        }
        case MaskWriteRegister: {
            if (m.size() != 8) return error(fn, IllegalDataValue);
            auto it = holding.find(get16(&m[2]));
            if (it == holding.end()) return error(fn, IllegalDataAddress);
            const uint16_t a = get16(&m[4]), o = get16(&m[6]);
            it->second = uint16_t((it->second & a) | (o & ~a));
            return m;
        }
        default:
            return error(fn, IllegalFunction);
        }
    }

private:
    Bytes error(uint8_t fn, uint8_t code) const { return Bytes{m_unit, uint8_t(fn | 0x80), code}; }

    Bytes readBits(const Bytes &m, const std::map<uint16_t, uint8_t> &table) const
    {
        if (m.size() != 6) return error(m[1], IllegalDataValue);
        const int addr = get16(&m[2]), qty = get16(&m[4]);
        if (qty < 1 || qty > kMaxReadBits) return error(m[1], IllegalDataValue);
        Bytes r{m_unit, m[1], uint8_t((qty + 7) / 8)};
        r.resize(3 + size_t((qty + 7) / 8), 0);
        for (int i = 0; i < qty; ++i) {
            auto it = table.find(uint16_t(addr + i));
            if (it == table.end() || addr + i > 0xFFFF) return error(m[1], IllegalDataAddress);
            if (it->second) r[3 + size_t(i / 8)] |= uint8_t(1 << (i % 8));
        }
        return r;
    }

    Bytes readRegs(const Bytes &m, const std::map<uint16_t, uint16_t> &table) const
    {
        if (m.size() != 6) return error(m[1], IllegalDataValue);
        const int addr = get16(&m[2]), qty = get16(&m[4]);
        if (qty < 1 || qty > kMaxReadRegisters) return error(m[1], IllegalDataValue);
        Bytes r{m_unit, m[1], uint8_t(qty * 2)};
        for (int i = 0; i < qty; ++i) {
            auto it = table.find(uint16_t(addr + i));
            if (it == table.end() || addr + i > 0xFFFF) return error(m[1], IllegalDataAddress);
            put16(r, it->second);
        }
        return r;
    }

    uint8_t m_unit;
};

} // namespace modbus
} // namespace iwp
