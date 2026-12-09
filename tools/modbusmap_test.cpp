// Run from the repo root:
//   g++ -std=c++17 -Wall -Wextra -Isdk/include -Iplugins/device/modbus tools/modbusmap_test.cpp -o /tmp/modbusmap_test && /tmp/modbusmap_test
// The register map of the Modbus plugin: validation, planning of reads against a model of a slave, the conversion of
// values, what a write is allowed to do in each mode, and the addresses in the form of PLC documentation.
#include "modbusmap.h"

#include <cstdio>

#define CHECK(c) do{ if(!(c)){ printf("FAIL line %d: %s\n",__LINE__,#c); return 1;} }while(0)
using namespace modbusmap;

static RegisterDef reg(const char *name, Area area, int address, mb::Format f = mb::Format::U16)
{
    RegisterDef d;
    d.name = name;
    d.area = area;
    d.address = address;
    d.format = f;
    return d;
}

int main()
{
    // ---- validation
    {
        std::vector<RegisterDef> m = {reg("speed", Area::Holding, 0), reg("temp", Area::Input, 5, mb::Format::F32)};
        std::string e;
        CHECK(validate(m, e));
        m.push_back(reg("speed", Area::Input, 9));
        CHECK(!validate(m, e) && e.find("twice") != std::string::npos);
        m.pop_back();
        m.push_back(reg("bad name", Area::Input, 9));
        CHECK(!validate(m, e));
        m.pop_back();
        m.push_back(reg("", Area::Input, 9));
        CHECK(!validate(m, e));
        m.pop_back();
        m.push_back(reg("last", Area::Holding, 65535, mb::Format::U32));   // a 32 bit value does not fit into the last register
        CHECK(!validate(m, e) && e.find("address") != std::string::npos);
        m.back() = reg("last", Area::Holding, 65534, mb::Format::U32);
        CHECK(validate(m, e));
        m.back().scale = 0;
        CHECK(!validate(m, e));
        m.back().scale = 1;
        m.back().min = 5;
        m.back().max = 1;
        CHECK(!validate(m, e));
    }

    // ---- conversion
    {
        RegisterDef d = reg("t", Area::Input, 0, mb::Format::S16);
        d.scale = 0.1;
        d.offset = -40;
        CHECK(std::fabs(toEngineering(d, 650) - 25.0) < 1e-9);
        double raw = 0;
        CHECK(toRaw(d, 25.0, raw) && std::fabs(raw - 650) < 1e-9);
        d.scale = 0;
        CHECK(!toRaw(d, 1, raw));
        d.scale = 1;
        CHECK(!toRaw(d, NAN, raw) && !toRaw(d, INFINITY, raw));
    }

    // ---- planning of reads, checked against a model of a slave that has the whole map
    {
        std::vector<RegisterDef> m = {
            reg("a", Area::Holding, 0),
            reg("b", Area::Holding, 1, mb::Format::F32),
            reg("c", Area::Holding, 3),
            reg("far", Area::Holding, 100),
            reg("sensor", Area::Input, 10, mb::Format::F32),
            reg("run", Area::Coil, 0),
            reg("alarm", Area::Discrete, 3),
        };
        auto plans = planReads(m, 0, 125, 2000);
        CHECK(plans.size() == 5);   // holding 0..3, holding 100, input, coil, discrete
        CHECK(plans[0].area == Area::Holding && plans[0].span.address == 0 && plans[0].span.count == 4 && plans[0].members.size() == 3);
        CHECK(plans[1].span.address == 100 && plans[1].members == std::vector<size_t>({3}));
        CHECK(plans[2].area == Area::Input && plans[2].span.count == 2);
        CHECK(plans[3].area == Area::Coil && plans[4].area == Area::Discrete);
        plans = planReads(m, 100, 125, 2000);      // the gap of 96 registers is read through
        CHECK(plans.size() == 4 && plans[0].span.count == 101 && plans[0].members.size() == 4);
        plans = planReads(m, 100, 50, 2000);       // a device that answers 50 registers at most
        CHECK(plans.size() == 5);
        for (const ReadPlan &p : plans)
            CHECK(p.span.count <= 50);

        // the plan is executed against the model of a slave: every value of the map must come out right
        mb::SlaveModel s(7);
        for (int i = 0; i < 200; ++i) {
            s.holding[uint16_t(i)] = uint16_t(i * 3);
            s.input[uint16_t(i)] = uint16_t(1000 + i);
            s.coils[uint16_t(i)] = uint8_t(i % 2);
            s.discrete[uint16_t(i)] = uint8_t(i % 2 == 0);
        }
        std::vector<uint16_t> f32;
        CHECK(mb::encodeValue(mb::Format::F32, 12.5, mb::Order(), f32));
        s.holding[1] = f32[0];
        s.holding[2] = f32[1];
        for (int gap : {0, 5, 100}) {
            std::vector<double> got(m.size(), -1);
            for (const ReadPlan &p : planReads(m, gap, 125, 2000)) {
                const mb::Bytes rq = mb::readRequest(7, readFunction(p.area), p.span.address, p.span.count);
                CHECK(!rq.empty());
                const mb::Reply r = mb::parseReply(rq, s.handle(rq));
                CHECK(r.ok);
                for (size_t i : p.members) {
                    const RegisterDef &d = m[i];
                    const size_t at = size_t(d.address - p.span.address);
                    if (isBits(d.area))
                        got[i] = r.bits[at];
                    else
                        CHECK(mb::decodeValue(d.format, &r.registers[at], r.registers.size() - at, mb::Order(), got[i]));
                }
            }
            CHECK(got[0] == 0 && got[1] == 12.5 && got[2] == 9 && got[3] == 300);
            CHECK(got[5] == 0 && got[6] == 0);   // coil 0 is 0, discrete 3 is 0 (3 is odd)
        }
        // a plan covers every register once
        for (int gap : {0, 3, 50}) {
            std::vector<int> times(m.size(), 0);
            for (const ReadPlan &p : planReads(m, gap))
                for (size_t i : p.members)
                    ++times[i];
            for (int t : times)
                CHECK(t == 1);
        }
        CHECK(planReads({}, 0).empty());
    }

    // ---- what a write may do
    {
        RegisterDef speed = reg("speed", Area::Holding, 0);
        speed.writable = true;
        speed.min = 0;
        speed.max = 3000;
        RegisterDef locked = reg("locked", Area::Holding, 1);
        RegisterDef sensor = reg("sensor", Area::Input, 0);
        sensor.writable = true;   // a mistake in the map: the area still wins
        RegisterDef run = reg("run", Area::Coil, 0);
        run.writable = true;

        CHECK(!checkWrite(WriteMode::ReadOnly, &speed, speed.area, 100).allowed);
        CHECK(!checkWrite(WriteMode::ReadOnly, nullptr, Area::Holding, 100).allowed);
        CHECK(checkWrite(WriteMode::Protected, &speed, speed.area, 100).allowed);
        CHECK(checkWrite(WriteMode::Protected, &speed, speed.area, 0).allowed && checkWrite(WriteMode::Protected, &speed, speed.area, 3000).allowed);
        CHECK(!checkWrite(WriteMode::Protected, &speed, speed.area, -1).allowed);
        CHECK(!checkWrite(WriteMode::Protected, &speed, speed.area, 3001).allowed);
        CHECK(!checkWrite(WriteMode::Protected, &locked, locked.area, 5).allowed);       // not marked writable
        CHECK(!checkWrite(WriteMode::Protected, nullptr, Area::Holding, 5).allowed);     // not in the map
        CHECK(!checkWrite(WriteMode::Protected, &sensor, sensor.area, 5).allowed);
        CHECK(checkWrite(WriteMode::Protected, &run, run.area, 1).allowed);
        // the free mode: everything the protocol can write, the limits are ignored
        CHECK(checkWrite(WriteMode::Free, &locked, locked.area, 5).allowed);
        CHECK(checkWrite(WriteMode::Free, &speed, speed.area, 99999).allowed);
        CHECK(checkWrite(WriteMode::Free, nullptr, Area::Coil, 1).allowed);
        CHECK(!checkWrite(WriteMode::Free, &sensor, sensor.area, 5).allowed);
        CHECK(!checkWrite(WriteMode::Free, nullptr, Area::Discrete, 1).allowed);
        CHECK(!checkWrite(WriteMode::Free, nullptr, Area::Input, 1).allowed);
        CHECK(checkWrite(WriteMode::Protected, &locked, locked.area, 5).reason.find("locked") != std::string::npos);
        CHECK(!checkWrite(WriteMode::ReadOnly, &speed, speed.area, 100).reason.empty());
    }

    // ---- addresses as in the documentation
    {
        CHECK(displayAddress(Area::Holding, 0, true) == "40001" && displayAddress(Area::Input, 0, true) == "30001");
        CHECK(displayAddress(Area::Coil, 0, true) == "00001" && displayAddress(Area::Discrete, 0, true) == "10001");
        CHECK(displayAddress(Area::Holding, 9998, true) == "49999");
        CHECK(displayAddress(Area::Holding, 9999, true) == "410000" && displayAddress(Area::Holding, 65535, true) == "465536");
        CHECK(displayAddress(Area::Coil, 12, true) == "00013" && displayAddress(Area::Coil, 10000, true) == "010001");
        CHECK(displayAddress(Area::Holding, 123, false) == "123");
        // every address of every area survives the round trip, in both forms
        for (Area a : {Area::Holding, Area::Input, Area::Coil, Area::Discrete})
            for (int addr = 0; addr < 65536; addr += 37) {
                int back = -1;
                CHECK(parseAddress(a, displayAddress(a, addr, true), true, back) && back == addr);
                CHECK(parseAddress(a, displayAddress(a, addr, false), false, back) && back == addr);
            }
        int out = -1;
        CHECK(parseAddress(Area::Holding, "0x10", false, out) && out == 16);
        CHECK(!parseAddress(Area::Holding, "65536", false, out) && !parseAddress(Area::Holding, "-1", false, out));
        CHECK(!parseAddress(Area::Holding, "abc", false, out) && !parseAddress(Area::Holding, "", false, out));
        CHECK(!parseAddress(Area::Input, "40001", true, out));    // the number of another area
        CHECK(!parseAddress(Area::Holding, "40000", true, out));  // there is no register 0 in this form
        CHECK(!parseAddress(Area::Holding, "4001", true, out));
        Area area = Area::Holding;
        CHECK(areaFromId("input", area) && area == Area::Input && !areaFromId("nonsense", area));
    }

    printf("ALL OK\n");
    return 0;
}
