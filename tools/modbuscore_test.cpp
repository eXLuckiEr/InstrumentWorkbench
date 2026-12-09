// Run from the repo root:
//   g++ -std=c++17 -Wall -Wextra -Isdk/include tools/modbuscore_test.cpp -o /tmp/modbuscore_test && /tmp/modbuscore_test
// The Modbus core against a model of a slave: requests, replies, exceptions, value formats, grouping of reads and the
// two framings (TCP, RTU) with bytes cut at any place, garbage, damaged CRC and echo.
#include "iwp/modbuscore.h"

#include <cstdio>

#define CHECK(c) do{ if(!(c)){ printf("FAIL line %d: %s\n",__LINE__,#c); return 1;} }while(0)
using namespace iwp::modbus;

static unsigned g_seed = 12345;
static unsigned rnd()
{
    g_seed = g_seed * 1103515245u + 12345u;
    return (g_seed >> 16) & 0x7FFF;
}

static SlaveModel makeSlave(uint8_t unit = 17)
{
    SlaveModel s(unit);
    for (int i = 0; i < 300; ++i) {
        s.holding[uint16_t(i)] = uint16_t(1000 + i);
        s.input[uint16_t(i)] = uint16_t(5000 + i);
        s.coils[uint16_t(i)] = uint8_t(i % 3 == 0);
        s.discrete[uint16_t(i)] = uint8_t(i % 5 == 0);
    }
    return s;
}

// request -> the slave -> parsed reply
static Reply ask(SlaveModel &s, const Bytes &request)
{
    return parseReply(request, s.handle(request));
}

int main()
{
    // ---- CRC: the example of the specification (01 03 00 00 00 0A -> C5 CD)
    {
        const uint8_t d[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0A};
        CHECK(crc16(d, sizeof d) == 0xCDC5);
        const uint8_t e[] = {0x01, 0x04, 0x02, 0xFF, 0xFF};   // 0xB8 0x80 on the line
        CHECK(crc16(e, sizeof e) == 0x80B8);
    }

    // ---- the requests are the bytes of the specification
    {
        CHECK(readRequest(17, ReadHoldingRegisters, 0x006B, 3) == Bytes({17, 3, 0x00, 0x6B, 0x00, 0x03}));
        CHECK(writeSingleCoil(17, 0x00AC, true) == Bytes({17, 5, 0x00, 0xAC, 0xFF, 0x00}));
        CHECK(writeSingleRegister(17, 1, 3) == Bytes({17, 6, 0x00, 0x01, 0x00, 0x03}));
        CHECK(writeCoils(17, 0x0013, {1, 0, 1, 1, 0, 0, 1, 1, 1, 0}) == Bytes({17, 15, 0x00, 0x13, 0x00, 0x0A, 2, 0xCD, 0x01}));
        CHECK(writeRegisters(17, 1, {0x000A, 0x0102}) == Bytes({17, 16, 0x00, 0x01, 0x00, 0x02, 4, 0x00, 0x0A, 0x01, 0x02}));
        CHECK(maskWriteRegister(17, 4, 0x00F2, 0x0025) == Bytes({17, 22, 0x00, 0x04, 0x00, 0xF2, 0x00, 0x25}));
        // the limits
        CHECK(readRequest(1, ReadHoldingRegisters, 0, 125).size() == 6);
        CHECK(readRequest(1, ReadHoldingRegisters, 0, 126).empty());
        CHECK(readRequest(1, ReadHoldingRegisters, 0, 0).empty());
        CHECK(readRequest(1, ReadHoldingRegisters, 65535, 2).empty());   // beyond the address space
        CHECK(readRequest(1, ReadCoils, 0, 2000).size() == 6 && readRequest(1, ReadCoils, 0, 2001).empty());
        CHECK(readRequest(1, WriteSingleCoil, 0, 1).empty());
        CHECK(writeRegisters(1, 0, std::vector<uint16_t>(123, 0)).size() == 7 + 246);
        CHECK(writeRegisters(1, 0, std::vector<uint16_t>(124, 0)).empty());
        CHECK(writeCoils(1, 0, std::vector<uint8_t>(1969, 1)).empty());
    }

    // ---- the slave and the replies
    {
        SlaveModel s = makeSlave();
        Reply r = ask(s, readRequest(17, ReadHoldingRegisters, 10, 3));
        CHECK(r.ok && r.registers == std::vector<uint16_t>({1010, 1011, 1012}));
        r = ask(s, readRequest(17, ReadInputRegisters, 0, 125));
        CHECK(r.ok && r.registers.size() == 125 && r.registers[124] == 5124);
        r = ask(s, readRequest(17, ReadCoils, 0, 10));
        CHECK(r.ok && r.bits == std::vector<uint8_t>({1, 0, 0, 1, 0, 0, 1, 0, 0, 1}));
        r = ask(s, readRequest(17, ReadDiscreteInputs, 3, 9));
        CHECK(r.ok && r.bits.size() == 9 && r.bits[2] == 1 && r.bits[7] == 1 && r.bits[0] == 0);
        // writes come back as the echo and change the tables
        CHECK(ask(s, writeSingleRegister(17, 20, 777)).ok && s.holding[20] == 777);
        CHECK(ask(s, writeSingleCoil(17, 1, true)).ok && s.coils[1] == 1);
        CHECK(ask(s, writeSingleCoil(17, 1, false)).ok && s.coils[1] == 0);
        CHECK(ask(s, writeRegisters(17, 30, {1, 2, 3})).ok && s.holding[30] == 1 && s.holding[32] == 3);
        CHECK(ask(s, writeCoils(17, 100, {1, 1, 0, 1})).ok && s.coils[100] == 1 && s.coils[102] == 0 && s.coils[103] == 1);
        s.holding[4] = 0x0012;
        CHECK(ask(s, maskWriteRegister(17, 4, 0x00F2, 0x0025)).ok && s.holding[4] == 0x0017);   // the example of the specification
        // exceptions
        r = ask(s, readRequest(17, ReadHoldingRegisters, 299, 5));
        CHECK(!r.ok && r.exception == IllegalDataAddress);
        r = ask(s, Bytes{17, 99});
        CHECK(!r.ok && r.exception == IllegalFunction);
        s.forceException = ServerDeviceBusy;
        r = ask(s, readRequest(17, ReadHoldingRegisters, 0, 1));
        CHECK(!r.ok && r.exception == ServerDeviceBusy && r.error.find("busy") != std::string::npos);
        s.forceException = 0;
        // another unit does not answer at all
        CHECK(s.handle(readRequest(18, ReadHoldingRegisters, 0, 1)).empty());
        // a reply that is wrong
        const Bytes rq = readRequest(17, ReadHoldingRegisters, 0, 2);
        CHECK(!parseReply(rq, Bytes{17, 3, 4, 0, 1, 0}).ok);                    // short
        CHECK(!parseReply(rq, Bytes{18, 3, 4, 0, 1, 0, 2}).ok);                 // other unit
        CHECK(!parseReply(rq, Bytes{17, 4, 4, 0, 1, 0, 2}).ok);                 // other function
        CHECK(!parseReply(rq, Bytes{17, 3, 6, 0, 1, 0, 2}).ok);                 // byte count lies
        { const Reply x = parseReply(rq, Bytes{17, 0x83, 2, 0}); CHECK(!x.ok && x.exception == 0); }   // an exception reply of a wrong length
        CHECK(!parseReply(writeSingleRegister(17, 1, 2), writeSingleRegister(17, 1, 3)).ok);   // another value echoed
    }

    // ---- value formats
    {
        const Order be, lowFirst{true, false}, swapped{false, true}, both{true, true};
        std::vector<uint16_t> r;
        double v = 0;
        // 32 bit float 123.456: 0x42F6E979
        CHECK(encodeValue(Format::F32, 123.456, be, r) && r == std::vector<uint16_t>({0x42F6, 0xE979}));
        CHECK(decodeValue(Format::F32, r.data(), r.size(), be, v) && std::fabs(v - 123.456) < 1e-4);
        CHECK(encodeValue(Format::F32, 123.456, lowFirst, r) && r == std::vector<uint16_t>({0xE979, 0x42F6}));
        CHECK(decodeValue(Format::F32, r.data(), r.size(), lowFirst, v) && std::fabs(v - 123.456) < 1e-4);
        CHECK(encodeValue(Format::F32, 123.456, swapped, r) && r == std::vector<uint16_t>({0xF642, 0x79E9}));
        CHECK(encodeValue(Format::F32, 123.456, both, r) && r == std::vector<uint16_t>({0x79E9, 0xF642}));
        for (Format f : {Format::U16, Format::S16, Format::U32, Format::S32, Format::F32, Format::U64, Format::S64, Format::F64})
            for (const Order &o : {be, lowFirst, swapped, both}) {
                const double values[] = {0, 1, 100, 12345};
                for (double x : values) {
                    CHECK(encodeValue(f, x, o, r) && int(r.size()) == formatWords(f));
                    CHECK(decodeValue(f, r.data(), r.size(), o, v) && v == x);
                }
            }
        CHECK(encodeValue(Format::S16, -2, be, r) && r == std::vector<uint16_t>({0xFFFE}));
        CHECK(decodeValue(Format::S16, r.data(), 1, be, v) && v == -2);
        CHECK(encodeValue(Format::S32, -100000, lowFirst, r) && decodeValue(Format::S32, r.data(), 2, lowFirst, v) && v == -100000);
        CHECK(encodeValue(Format::F64, -0.000123, both, r) && decodeValue(Format::F64, r.data(), 4, both, v) && v == -0.000123);
        CHECK(encodeValue(Format::S64, -5000000000.0, be, r) && decodeValue(Format::S64, r.data(), 4, be, v) && v == -5000000000.0);
        // out of range, not a number, not enough registers
        CHECK(!encodeValue(Format::U16, 65536, be, r) && !encodeValue(Format::U16, -1, be, r));
        CHECK(!encodeValue(Format::S16, 32768, be, r) && !encodeValue(Format::U32, 4294967296.0, be, r));
        CHECK(!encodeValue(Format::S32, NAN, be, r) && !encodeValue(Format::U16, INFINITY, be, r));
        const uint16_t one[] = {1};
        CHECK(!decodeValue(Format::U32, one, 1, be, v));
        bool ok = false;
        CHECK(formatFromName("f32", &ok) == Format::F32 && ok);
        formatFromName("nonsense", &ok);
        CHECK(!ok);
        CHECK(std::string(formatName(Format::S64)) == "s64");
    }

    // ---- grouping of reads
    {
        auto g = groupSpans({{10, 1}, {11, 2}, {20, 1}, {0, 1}, {200, 2}}, 0, 125);
        CHECK(g.size() == 4 && g[0].address == 0 && g[1].address == 10 && g[1].count == 3 && g[2].address == 20 && g[3].address == 200);
        g = groupSpans({{10, 1}, {11, 2}, {20, 1}, {0, 1}, {200, 2}}, 8, 125);   // gaps of up to 8 registers are read through
        CHECK(g.size() == 3 && g[0].address == 0 && g[0].count == 1 && g[1].address == 10 && g[1].count == 11);
        g = groupSpans({{0, 100}, {100, 100}}, 0, 125);   // a request never exceeds the limit
        CHECK(g.size() == 2 && g[0].count == 100 && g[1].address == 100);
        g = groupSpans({{0, 2}, {1, 4}, {2, 1}}, 0, 125);   // overlaps
        CHECK(g.size() == 1 && g[0].address == 0 && g[0].count == 5);
        CHECK(groupSpans({}, 0, 125).empty());
    }

    // ---- TCP framing: bytes cut at any place, garbage, a late reply
    {
        SlaveModel s = makeSlave();
        TcpFramer f;
        const Bytes rq = readRequest(17, ReadHoldingRegisters, 10, 4);
        const Bytes wire = f.encode(rq);
        CHECK(wire.size() == 6 + rq.size() && get16(&wire[0]) == 1 && get16(&wire[2]) == 0 && get16(&wire[4]) == rq.size());
        // the slave side of the line: the header of the request is copied into the reply
        Bytes pdu = s.handle(rq);
        Bytes reply;
        put16(reply, get16(&wire[0]));
        put16(reply, 0);
        put16(reply, uint16_t(pdu.size()));
        reply.insert(reply.end(), pdu.begin(), pdu.end());
        for (size_t cut = 0; cut <= reply.size(); ++cut) {
            TcpFramer g;
            g.encode(rq);
            auto a = g.feed(reply.data(), cut);
            auto b = g.feed(reply.data() + cut, reply.size() - cut);
            CHECK(a.size() + b.size() == 1);
            const Bytes &got = a.empty() ? b[0] : a[0];
            CHECK(got == pdu && parseReply(rq, got).ok);
        }
        // one byte at a time
        {
            TcpFramer g;
            g.encode(rq);
            std::vector<Bytes> all;
            for (uint8_t b : reply)
                for (Bytes &m : g.feed(&b, 1))
                    all.push_back(m);
            CHECK(all.size() == 1 && all[0] == pdu);
        }
        // garbage in front: found again
        {
            TcpFramer g;
            g.encode(rq);
            Bytes dirty = {0xFF, 0x13, 0x77};
            dirty.insert(dirty.end(), reply.begin(), reply.end());
            auto m = g.feed(dirty.data(), dirty.size());
            CHECK(m.size() == 1 && m[0] == pdu && g.dropped() >= 3);
        }
        // a reply to an older request (another transaction id) is not the answer
        {
            TcpFramer g;
            g.encode(rq);       // id 1
            g.encode(rq);       // id 2: the first one timed out
            auto m = g.feed(reply.data(), reply.size());   // the reply of id 1
            CHECK(m.empty() && g.stale() == 1);
            Bytes second = reply;
            second[1] = 2;
            m = g.feed(second.data(), second.size());
            CHECK(m.size() == 1);
        }
        // the id wraps around after 65535 requests
        {
            TcpFramer g;
            Bytes last;
            for (int i = 0; i < 65537; ++i)
                last = g.encode(rq);
            CHECK(get16(&last[0]) == 1);
        }
    }

    // ---- RTU framing
    {
        SlaveModel s = makeSlave();
        const Bytes requests[] = {
            readRequest(17, ReadHoldingRegisters, 10, 4), readRequest(17, ReadInputRegisters, 0, 125),
            readRequest(17, ReadCoils, 0, 19),            readRequest(17, ReadDiscreteInputs, 0, 8),
            writeSingleRegister(17, 20, 5),               writeSingleCoil(17, 2, true),
            writeRegisters(17, 40, {1, 2, 3}),            writeCoils(17, 100, {1, 0, 1}),
            maskWriteRegister(17, 4, 0xFF00, 0x0012),     readRequest(17, ReadHoldingRegisters, 290, 20),   // exception
            Bytes{17, 99},                                                                                  // exception (illegal function)
        };
        for (const Bytes &rq : requests) {
            RtuFramer probe;
            probe.encode(rq);
            const Bytes pdu = s.handle(rq);
            Bytes reply = pdu;
            const uint16_t crc = crc16(reply.data(), reply.size());
            reply.push_back(uint8_t(crc & 0xFF));
            reply.push_back(uint8_t(crc >> 8));
            // every place to cut the bytes in two, with the same replies fed again for a second pass of garbage
            for (size_t cut = 0; cut <= reply.size(); ++cut) {
                RtuFramer f;
                f.encode(rq);
                auto a = f.feed(reply.data(), cut);
                auto b = f.feed(reply.data() + cut, reply.size() - cut);
                CHECK(a.size() + b.size() == 1);
                CHECK((a.empty() ? b[0] : a[0]) == pdu);
            }
            // random cuts and garbage in front
            for (int round = 0; round < 40; ++round) {
                RtuFramer f;
                f.encode(rq);
                Bytes stream;
                const int junk = int(rnd() % 6);
                for (int i = 0; i < junk; ++i)
                    stream.push_back(uint8_t(rnd()));
                stream.insert(stream.end(), reply.begin(), reply.end());
                std::vector<Bytes> got;
                for (size_t pos = 0; pos < stream.size();) {
                    const size_t n = 1 + rnd() % 7;
                    const size_t take = std::min(n, stream.size() - pos);
                    for (Bytes &m : f.feed(&stream[pos], take))
                        got.push_back(m);
                    pos += take;
                }
                // garbage may happen to look like the start of a frame and swallow the beginning of the reply: then there
                // is nothing, but never a wrong frame
                CHECK(got.empty() || (got.size() == 1 && got[0] == pdu));
            }
        }
        // the damaged CRC is not an answer, and the right frame after it is found
        {
            const Bytes rq = readRequest(17, ReadHoldingRegisters, 10, 2);
            Bytes pdu = s.handle(rq), reply = pdu;
            const uint16_t crc = crc16(reply.data(), reply.size());
            reply.push_back(uint8_t(crc & 0xFF));
            reply.push_back(uint8_t(crc >> 8));
            RtuFramer f;
            f.encode(rq);
            Bytes broken = reply;
            broken[4] ^= 0x01;
            CHECK(f.feed(broken.data(), broken.size()).empty() && f.crcErrors() >= 1);
            f.encode(rq);
            auto m = f.feed(reply.data(), reply.size());
            CHECK(m.size() == 1 && m[0] == pdu);
        }
        // a frame of another unit is not the answer
        {
            SlaveModel other = makeSlave(5);
            const Bytes rq = readRequest(17, ReadHoldingRegisters, 10, 2);
            const Bytes rq5 = readRequest(5, ReadHoldingRegisters, 10, 2);
            Bytes pdu = other.handle(rq5), reply = pdu;
            const uint16_t crc = crc16(reply.data(), reply.size());
            reply.push_back(uint8_t(crc & 0xFF));
            reply.push_back(uint8_t(crc >> 8));
            RtuFramer f;
            f.encode(rq);
            CHECK(f.feed(reply.data(), reply.size()).empty() && f.stale() == 1);
        }
        // echo of the request (RS-485 adapters that hear themselves)
        {
            const Bytes rq = readRequest(17, ReadHoldingRegisters, 10, 2);
            Bytes pdu = s.handle(rq), reply = pdu;
            const uint16_t crc = crc16(reply.data(), reply.size());
            reply.push_back(uint8_t(crc & 0xFF));
            reply.push_back(uint8_t(crc >> 8));
            for (size_t cut = 0; cut < 20; ++cut) {
                RtuFramer f;
                f.setEcho(true);
                const Bytes wire = f.encode(rq);
                Bytes stream = wire;
                stream.insert(stream.end(), reply.begin(), reply.end());
                const size_t c = std::min(cut, stream.size());
                auto a = f.feed(stream.data(), c);
                auto b = f.feed(stream.data() + c, stream.size() - c);
                CHECK(a.size() + b.size() == 1 && (a.empty() ? b[0] : a[0]) == pdu);
            }
            // a write is echoed by the slave too: the copy of the adapter and the answer are the same bytes
            const Bytes wr = writeSingleRegister(17, 20, 5);
            RtuFramer f;
            f.setEcho(true);
            Bytes wire = f.encode(wr);
            Bytes stream = wire;
            stream.insert(stream.end(), wire.begin(), wire.end());
            auto m = f.feed(stream.data(), stream.size());
            CHECK(m.size() == 1 && m[0] == wr);
            // the adapter does not echo (the setting is on, the bytes are not a copy): the answer is not lost
            RtuFramer g;
            g.setEcho(true);
            g.encode(rq);
            m = g.feed(reply.data(), reply.size());
            CHECK(m.size() == 1 && m[0] == pdu);
        }
        CHECK(rtuReplyLength(nullptr, 0) == 0);
        const uint8_t unknown[] = {1, 0x55};
        CHECK(rtuReplyLength(unknown, 2) == -1);
        const uint8_t exc[] = {1, 0x83};
        CHECK(rtuReplyLength(exc, 2) == 5);
    }

    // ---- the whole path: builders -> framing -> slave -> framing -> parser
    {
        SlaveModel s = makeSlave();
        TcpFramer tcp;
        RtuFramer rtu;
        const Bytes rq = writeRegisters(17, 50, {0x1234, 0x5678});
        Bytes wire = tcp.encode(rq);
        Bytes inner(wire.begin() + 6, wire.end());
        Bytes pdu = s.handle(inner);
        Bytes reply;
        put16(reply, get16(&wire[0]));
        put16(reply, 0);
        put16(reply, uint16_t(pdu.size()));
        reply.insert(reply.end(), pdu.begin(), pdu.end());
        auto m = tcp.feed(reply.data(), reply.size());
        CHECK(m.size() == 1 && parseReply(rq, m[0]).ok && s.holding[50] == 0x1234 && s.holding[51] == 0x5678);
        (void)rtu;
    }

    printf("ALL OK\n");
    return 0;
}
