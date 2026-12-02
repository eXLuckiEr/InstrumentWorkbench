// Run from the repo root:
//   g++ -std=c++17 -Wall -Wextra -Iplugins/device/ut61eplus tools/ut61core_test.cpp -o /tmp/ut61t && /tmp/ut61t
// The message format of the UNI-T UT61E+ (plugins/device/ut61eplus/ut61core.h), on a frame captured from a real meter.
#include "ut61core.h"

#include <cstdio>

#define CHECK(c) do{ if(!(c)){ printf("FAIL line %d: %s\n",__LINE__,#c); return 1;} }while(0)
using namespace ut61;

static std::vector<uint8_t> bytes(std::initializer_list<int> l)
{
    std::vector<uint8_t> v;
    for (int x : l)
        v.push_back(static_cast<uint8_t>(x));
    return v;
}

static std::vector<uint8_t> make(const std::vector<uint8_t> &body)
{
    std::vector<uint8_t> m = {kHeader0, kHeader1, static_cast<uint8_t>(body.size() + 2)};
    m.insert(m.end(), body.begin(), body.end());
    const uint16_t s = checksum(m.data(), m.size());
    m.push_back(static_cast<uint8_t>(s >> 8));
    m.push_back(static_cast<uint8_t>(s & 0xFF));
    return m;
}

int main()
{
    // the request that works on the real meter
    CHECK(buildRequest(kCmdMeasure) == bytes({0xAB, 0xCD, 0x03, 0x5E, 0x01, 0xD9}));

    // the answer of the real meter (captured)
    const auto real = bytes({0xAB, 0xCD, 0x10, 0x00, 0x30, 0x20, 0x30, 0x2E, 0x30, 0x30, 0x37, 0x38, 0x00, 0x00,
                             0x30, 0x30, 0x30, 0x03, 0x95});
    CHECK(real.size() == 19);
    CHECK(checksum(real.data(), real.size() - 2) == 0x0395);
    CHECK(make(std::vector<uint8_t>(real.begin() + 3, real.end() - 2)) == real);

    Scanner sc;
    auto got = sc.feed(real.data(), real.size());
    CHECK(got.size() == 1 && got[0] == real);
    Reading r;
    CHECK(parseMeasurement(got[0], &r));
    CHECK(r.mode == 0x00 && r.range == 0 && r.rangeRaw == 0x30);
    CHECK(r.numeric && r.text == "0.0078" && std::fabs(r.value - 0.0078) < 1e-12);
    CHECK(r.flags[0] == 0 && r.flags[1] == 0 && r.tail == bytes({0x30, 0x30, 0x30}));
    CHECK(std::string(modeName(r.mode)) == "AC V" && std::string(modeName(6)) == "Resistance" && std::string(modeName(0x42)).empty());
    // the dial positions read off a real meter
    {
        const struct { int code; const char *name; const char *unit; } dial[] = {
            {0x00, "AC V", "V"}, {0x01, "AC mV", "mV"}, {0x02, "DC V", "V"}, {0x03, "DC mV", "mV"}, {0x04, "Frequency", ""},
            {0x05, "Duty cycle", "%"}, {0x07, "Continuity", ""}, {0x08, "Diode", "V"}, {0x09, "Capacitance", ""},
            {0x0C, "DC \xC2\xB5" "A", "\xC2\xB5" "A"}, {0x0D, "AC \xC2\xB5" "A", "\xC2\xB5" "A"}, {0x0E, "DC mA", "mA"},
            {0x0F, "AC mA", "mA"}, {0x10, "DC A", "A"}, {0x11, "AC A", "A"}, {0x12, "hFE", ""}, {0x14, "NCV", ""},
            {0x19, "AC+DC V", "V"}};
        for (const auto &d : dial) {
            const ModeInfo m = modeInfo(static_cast<uint8_t>(d.code));
            CHECK(std::string(m.name) == d.name && std::string(m.unit) == d.unit);
        }
        CHECK(std::string(modeName(0x0A)).empty() && std::string(modeName(0x0B)).empty() && std::string(modeName(0x13)).empty());
    }
    CHECK(hex(bytes({0xAB, 0x05})) == "AB 05");

    // in pieces of every size, with garbage in front and two messages in a row
    for (size_t piece = 1; piece <= 7; ++piece) {
        Scanner s;
        std::vector<uint8_t> stream = bytes({0x00, 0xAB, 0x12, 0xFF});     // garbage, a lone AB
        stream.insert(stream.end(), real.begin(), real.end());
        stream.insert(stream.end(), real.begin(), real.end());
        size_t found = 0;
        for (size_t i = 0; i < stream.size(); i += piece)
            found += s.feed(&stream[i], std::min(piece, stream.size() - i)).size();
        CHECK(found == 2);
        CHECK(s.messages() == 2 && s.badChecksum() == 0);
    }

    // a wrong checksum is skipped and the next good message is found
    {
        Scanner s;
        auto bad = real;
        bad[8] ^= 0x01;
        std::vector<uint8_t> stream = bad;
        stream.insert(stream.end(), real.begin(), real.end());
        auto frames = s.feed(stream.data(), stream.size());
        CHECK(frames.size() == 1 && frames[0] == real);
        CHECK(s.badChecksum() >= 1);
    }
    // a header inside the data of a message does not break it
    {
        Scanner s;
        const auto m = make(bytes({0x06, 0x31, 0x20, 0x31, 0x2E, 0x30, 0xAB, 0xCD, 0x03, 0x00, 0x00, 0x30, 0x30, 0x30}));
        auto frames = s.feed(m.data(), m.size());
        CHECK(frames.size() == 1 && frames[0] == m);
    }
    // a silly length is not waited for
    {
        Scanner s;
        const auto junk = bytes({0xAB, 0xCD, 0xFF, 0x01, 0x02});
        CHECK(s.feed(junk.data(), junk.size()).empty());
        auto frames = s.feed(real.data(), real.size());
        CHECK(frames.size() == 1);
    }

    // value texts
    std::string t;
    double v = 0;
    CHECK(parseValueText("-12.345", &t, &v) && t == "-12.345" && v == -12.345);
    CHECK(parseValueText("  1.234", &t, &v) && t == "1.234" && v == 1.234);
    CHECK(parseValueText("21999  ", &t, &v) && v == 21999);
    CHECK(!parseValueText("  O.L  ", &t, &v) && t == "O.L");
    CHECK(!parseValueText("   OL  ", &t, &v) && t == "OL");
    CHECK(!parseValueText("       ", &t, &v) && t.empty());
    CHECK(!parseValueText(" 1.2.3 ", &t, &v));
    CHECK(!parseValueText("   -   ", &t, &v));
    {
        auto ol = make(bytes({0x06, 0x35, 0x20, 0x20, 0x20, 0x4F, 0x4C, 0x20, 0x00, 0x00, 0x30, 0x30, 0x30}));
        Reading o;
        CHECK(parseMeasurement(ol, &o) && !o.numeric && o.text == "OL" && o.mode == 6 && o.range == 5);
    }
    // not a measurement
    CHECK(!parseMeasurement(bytes({0xAB, 0xCD, 0x03, 0x5E, 0x01, 0xD9}), &r));

    printf("ALL OK\n");
    return 0;
}
