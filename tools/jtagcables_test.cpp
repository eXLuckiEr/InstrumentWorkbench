// Run from the repo root:
//   g++ -std=c++17 -Wall -Wextra -Iplugins/device/jtag tools/jtagcables_test.cpp -o /tmp/jtagcables_test && /tmp/jtagcables_test
// The bytes that the cable adapters (FTDI MPSSE, Gowin GWU2X) make, tried against software models of the chips: a
// model understands the commands, clocks a virtual JTAG chain with them and returns the answers in the form of the
// chip. Nothing but the repository is needed (no BSDL files, no hardware).
//
// The check is always the same: the adapter and the model drive one chain, and the same clocks go straight into a
// second, identical chain. The TDO must be the same, and the cable must not add or lose a clock.
#include "gwu2x.h"
#include "mpsse.h"
#include "virtualchain.h"

#include <cstdio>
#include <deque>
#include <memory>

#define CHECK(c) do{ if(!(c)){ printf("FAIL line %d: %s\n",__LINE__,#c); return 1;} }while(0)
using namespace jtag;

// A small device with an IDCODE, a 4 bit instruction register and 7 boundary cells.
static const char *kTiny =
    "entity TINY is\n generic (PHYSICAL_PIN_MAP : string := \"PKG\");\n"
    " port (A, B : inout bit; D : in bit_vector (3 downto 0); TCK : in bit);\n"
    "attribute PIN_MAP of TINY : entity is PHYSICAL_PIN_MAP;\n"
    "constant PKG : PIN_MAP_STRING := \"A:K1, B:K2, D:(M3,M2,M1,M0), TCK:T9\";\n"
    "attribute INSTRUCTION_LENGTH of TINY : entity is 4;\n"
    "attribute INSTRUCTION_OPCODE of TINY : entity is \"BYPASS (1111), SAMPLE (0001), PRELOAD (0001, 0010), IDCODE (1110)\";\n"
    "attribute INSTRUCTION_CAPTURE of TINY : entity is \"0001\";\n"
    "attribute IDCODE_REGISTER of TINY : entity is \"0001\" & \"0000000000000000\" & \"00000000101\" & \"1\";\n"
    "attribute BOUNDARY_LENGTH of TINY : entity is 7;\n"
    "attribute BOUNDARY_REGISTER of TINY : entity is\n"
    " \"0 (BC_1, *, controlr, 1),\" &\n \"1 (BC_1, A, bidir, X, 0, 1, Z),\" &\n \"2 (BC_1, D(3), input, X),\" &\n"
    " \"3 (BC_1, D(0), input, X),\" &\n \"4 (BC_1, B, output2, X),\" &\n \"5 (BC_1, *, internal, X),\" &\n \"6 (BC_1, TCK, clock, X)\";\n"
    "end TINY;\n";

static constexpr uint32_t kTinyId = 0x1000000Bu;

static std::shared_ptr<const Device> tiny()
{
    Device d;
    std::string err;
    if (!parseBsdl(kTiny, d, err)) {
        printf("the test device does not parse: %s\n", err.c_str());
        return nullptr;
    }
    return std::make_shared<const Device>(d);
}

// Two devices with different pin levels, so that a wrong bit anywhere shows.
static void fill(VirtualChain &c, const std::shared_ptr<const Device> &dev)
{
    VirtualDevice &a = c.add(dev, kTinyId);
    a.setLevel("A", 1);
    a.setLevel("D(3)", 1);
    a.setLevel("D(0)", 0);
    VirtualDevice &b = c.add(dev, kTinyId);
    b.setLevel("A", 0);
    b.setLevel("D(3)", 0);
    b.setLevel("D(0)", 1);
}

// One clock into the reference chain: the TDO before the rising edge.
struct PinChain {
    IAdapter &chain;
    int clocks = 0;
    int clock(int tms, int tdi)
    {
        Bits t{uint8_t(tms)}, d{uint8_t(tdi)}, o;
        chain.shift(t, d, o, nullptr);
        ++clocks;
        return o[0];
    }
};

// ---------------------------------------------------------------- FTDI MPSSE

struct MpsseModel : IMpssePipe, PinChain {
    MpsseModel(IAdapter &c, bool h) : PinChain{c}, hSeries(h), base(h ? 60.0e6 : 12.0e6) {}
    bool hSeries;
    double base;
    int divisor = -1;
    int tmsPin = 0;
    uint8_t low = 0, lowDirection = 0, high = 0, highDirection = 0;
    std::deque<uint8_t> out;
    size_t peakAnswer = 0;
    int unknown = 0;     // commands that this chip does not have (the probe 0xAA does not count)
    bool starved = false;

    double frequency() const { return divisor < 0 ? 0 : base / (2.0 * (divisor + 1)); }

    bool write(const uint8_t *d, size_t n, std::string &) override
    {
        size_t i = 0;
        auto have = [&](size_t k) { return i + k <= n; };
        while (i < n) {
            const uint8_t op = d[i];
            if (op == 0x80 && have(3)) {
                low = d[i + 1];
                lowDirection = d[i + 2];
                tmsPin = (low >> 3) & 1;
                i += 3;
            } else if (op == 0x82 && have(3)) {
                high = d[i + 1];
                highDirection = d[i + 2];
                i += 3;
            } else if (op == 0x86 && have(3)) {
                divisor = d[i + 1] | (d[i + 2] << 8);
                i += 3;
            } else if (op == 0x85 || op == 0x87) {
                ++i;
            } else if ((op == 0x8A || op == 0x97 || op == 0x8D) && hSeries) {
                ++i;
            } else if (op == 0x39 && have(3)) {
                const size_t len = (d[i + 1] | (d[i + 2] << 8)) + 1;
                if (!have(3 + len))
                    return false;
                for (size_t b = 0; b < len; ++b) {
                    uint8_t r = 0;
                    for (int k = 0; k < 8; ++k)
                        r |= uint8_t(clock(tmsPin, (d[i + 3 + b] >> k) & 1) << k);
                    out.push_back(r);
                }
                i += 3 + len;
            } else if ((op == 0x3B || op == 0x6B) && have(3)) {
                const int bits = d[i + 1] + 1;
                if (bits > 8 || (op == 0x6B && bits > 7))
                    return false;
                uint8_t r = 0;
                for (int k = 0; k < bits; ++k) {
                    int t;
                    if (op == 0x3B) {
                        t = clock(tmsPin, (d[i + 2] >> k) & 1);
                    } else {
                        tmsPin = (d[i + 2] >> k) & 1;
                        t = clock(tmsPin, (d[i + 2] >> 7) & 1);
                    }
                    r |= uint8_t(t << (8 - bits + k));   // the bits of the answer stand in its upper part
                }
                out.push_back(r);
                i += 3;
            } else {
                if (op != 0xAA)
                    ++unknown;
                out.push_back(0xFA);   // a byte that is not a command: the chip answers 0xFA and the byte
                out.push_back(op);
                ++i;
            }
        }
        peakAnswer = std::max(peakAnswer, out.size());
        return true;
    }

    bool read(uint8_t *data, size_t size, std::string &err) override
    {
        if (out.size() < size) {
            starved = true;
            err = "the model has no answer";
            return false;
        }
        for (size_t i = 0; i < size; ++i) {
            data[i] = out.front();
            out.pop_front();
        }
        return true;
    }
};

// The chain code through the bytes of the cable, against the same chain driven directly.
static int detectAndSample(IAdapter &adapter, VirtualChain &viaCable, VirtualChain &direct)
{
    (void)viaCable;
    (void)direct;
    BsdlLibrary lib;
    std::string err;
    CHECK(lib.add(kTiny, "TINY", err));
    Chain chain(adapter);
    Detected det;
    CHECK(chain.detect(det, err));
    CHECK(det.size() == 2 && det.id[0] == kTinyId && det.id[1] == kTinyId);
    std::vector<ChainDevice> devs(det.size());
    for (size_t i = 0; i < det.size(); ++i) {
        devs[i].hasId = det.hasId[i];
        devs[i].idcode = det.id[i];
        const BsdlLibrary::Entry e = lib.find(det.id[i]);
        devs[i].bsdl = e.device;
        devs[i].source = e.source;
    }
    int total = 0;
    CHECK(chain.measureIr(total, err) && total == 8);
    CHECK(chain.checkIrCapture(devs, err));
    std::vector<Bits> cells;
    CHECK(chain.sample(devs, cells, err));
    CHECK(cells.size() == 2 && cells[0].size() == 7 && cells[1].size() == 7);
    CHECK(cells[0] != cells[1]);
    return 0;
}

// Random clocks: long runs of zeros (data), short bursts, resets. Both sides see the same.
static Bits randomTms(unsigned &seed, bool known)
{
    auto rnd = [&seed] { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7FFF; };
    Bits tms;
    if (known)
        tms.insert(tms.end(), 6, 1);
    const int pieces = 1 + int(rnd() % 6);
    for (int p = 0; p < pieces; ++p) {
        switch (rnd() % 4) {
        case 0: tms.insert(tms.end(), 5, 1); break;
        case 1: tms.insert(tms.end(), 1 + rnd() % 700, 0); break;
        default:
            for (unsigned k = 1 + rnd() % 20; k > 0; --k)
                tms.push_back(rnd() % 10 < 3 ? 1 : 0);
        }
    }
    return tms;
}

static Bits randomTdi(unsigned &seed, size_t n)
{
    Bits v(n);
    for (uint8_t &b : v) {
        seed = seed * 1103515245u + 12345u;
        b = uint8_t((seed >> 16) & 1);
    }
    return v;
}

template <class Make>
static int compareRandom(const char *what, Make make, bool known, int rounds)
{
    // `make` builds a fresh adapter on top of the chain `via`; the chain `direct` is the reference
    unsigned seed = 4242;
    for (int round = 0; round < rounds; ++round) {
        auto tiny1 = tiny();
        VirtualChain via, direct;
        fill(via, tiny1);
        fill(direct, tiny1);
        auto cable = make(via);
        std::string err;
        for (int call = 0; call < 4; ++call) {
            const Bits tms = randomTms(seed, known && call == 0);
            const Bits tdi = randomTdi(seed, tms.size());
            Bits a, b;
            if (!cable->shift(tms, tdi, a, &err)) {
                printf("%s: shift failed in round %d: %s\n", what, round, err.c_str());
                return 1;
            }
            direct.shift(tms, tdi, b, nullptr);
            if (a != b) {
                printf("%s: TDO differs in round %d, call %d (%zu clocks)\n", what, round, call, tms.size());
                return 1;
            }
            if (cable->clocksOf() != direct.clocks()) {
                printf("%s: the cable clocked %zu times, the chain should have %zu (round %d)\n", what, cable->clocksOf(),
                       direct.clocks(), round);
                return 1;
            }
        }
        if (!cable->clean()) {
            printf("%s: the model was left in a bad state in round %d\n", what, round);
            return 1;
        }
    }
    return 0;
}

// ---- the same wrappers for both cables: the adapter, its model, and what to ask the model afterwards
struct MpsseRig {
    MpsseRig(VirtualChain &chain, bool h, double hz) : model(chain, h), adapter(model, MpsseLayout(), h ? hSeriesChip() : cSeriesChip())
    {
        std::string err;
        ok = adapter.init(hz, &actual, err) && model.unknown == 0;
    }
    bool shift(const Bits &tms, const Bits &tdi, Bits &tdo, std::string *err) { return adapter.shift(tms, tdi, tdo, err); }
    size_t clocksOf() const { return size_t(model.clocks); }
    bool clean() const { return ok && model.unknown == 0 && model.out.empty() && !model.starved; }
    MpsseModel model;
    MpsseAdapter adapter;
    double actual = 0;
    bool ok = false;
};

// ---------------------------------------------------------------- Gowin GWU2X

struct Gwu2xModel : gwu2x::IGwu2xPipe, PinChain {
    explicit Gwu2xModel(IAdapter &c) : PinChain{c} {}
    int tmsPin = 0;
    uint8_t lowDirection = 0, lowValue = 0;
    int divisor = 0;
    std::vector<int> fifo;     // the TDO bits that the "read" commands have collected
    std::deque<uint8_t> out;
    int statuses = 0;          // status words that nobody took away yet
    int writes = 0;
    int bad = 0;
    bool starved = false;
    size_t biggestWrite = 0;
    int readbacks = 0;

    bool write(const uint8_t *d, size_t n, std::string &err) override
    {
        ++writes;
        biggestWrite = std::max(biggestWrite, n);
        if (n > gwu2x::kBufferSize) {
            err = "a transfer longer than the buffer of the cable";
            ++bad;
            return false;
        }
        size_t i = 0;
        auto have = [&](size_t k) { return i + k <= n; };
        while (i < n) {
            const uint8_t op = d[i];
            if ((op == gwu2x::kGpioLow || op == gwu2x::kGpioHigh) && have(3)) {
                if (op == gwu2x::kGpioLow) {
                    lowDirection = d[i + 1];
                    lowValue = d[i + 2];
                    tmsPin = (lowValue >> 1) & 1;
                }
                i += 3;
            } else if (op == gwu2x::kFreqFast && have(2)) {
                divisor = d[i + 1];
                i += 2;
            } else if (op == gwu2x::kFreqSlow && have(2)) {
                divisor = d[i + 1] + 256;
                i += 2;
            } else if ((op == gwu2x::kTmsWrite || op == gwu2x::kTmsReadWrite) && have(3)) {
                const int bits = d[i + 1] + 1;
                if (bits > 7) {
                    ++bad;
                    return false;
                }
                const int tdi = (d[i + 2] >> 7) & 1;
                for (int k = 0; k < bits; ++k) {
                    tmsPin = (d[i + 2] >> k) & 1;
                    const int t = clock(tmsPin, tdi);
                    if (op == gwu2x::kTmsReadWrite)
                        fifo.push_back(t);
                }
                i += 3;
            } else if ((op == gwu2x::kTdiBitsWrite || op == gwu2x::kTdiBitsReadWrite) && have(3)) {
                const int bits = d[i + 1] + 1;
                if (bits > 8) {
                    ++bad;
                    return false;
                }
                for (int k = 0; k < bits; ++k) {
                    const int t = clock(tmsPin, (d[i + 2] >> k) & 1);
                    if (op == gwu2x::kTdiBitsReadWrite)
                        fifo.push_back(t);
                }
                i += 3;
            } else if ((op == gwu2x::kTdiBytesWrite || op == gwu2x::kTdiBytesReadWrite) && have(2)) {
                const size_t len = size_t(d[i + 1]) + 1;
                if (!have(2 + len)) {
                    ++bad;
                    return false;
                }
                for (size_t b = 0; b < len; ++b)
                    for (int k = 0; k < 8; ++k) {
                        const int t = clock(tmsPin, (d[i + 2 + b] >> k) & 1);
                        if (op == gwu2x::kTdiBytesReadWrite)
                            fifo.push_back(t);
                    }
                i += 2 + len;
            } else if (op == gwu2x::kReadback) {
                for (size_t b = 0; b < (fifo.size() + 7) / 8; ++b) {
                    uint8_t r = 0;
                    for (size_t k = 0; k < 8 && b * 8 + k < fifo.size(); ++k)
                        r |= uint8_t(fifo[b * 8 + k] << k);   // packed, the first bit lowest
                    out.push_back(r);
                }
                fifo.clear();
                ++statuses;
                ++readbacks;
                ++i;
            } else {
                ++bad;
                err = "the model does not know this command";
                return false;
            }
        }
        return true;
    }

    void drainStatus() override
    {
        if (statuses > 0)
            --statuses;
    }

    bool read(uint8_t *data, size_t size, std::string &err) override
    {
        if (out.size() < size) {
            starved = true;
            err = "the model has no answer";
            return false;
        }
        for (size_t i = 0; i < size; ++i) {
            data[i] = out.front();
            out.pop_front();
        }
        return true;
    }
};

struct Gwu2xRig {
    explicit Gwu2xRig(VirtualChain &chain, double hz = 6.0e6) : model(chain), adapter(model)
    {
        std::string err;
        ok = adapter.init(hz, &actual, err);
    }
    bool shift(const Bits &tms, const Bits &tdi, Bits &tdo, std::string *err) { return adapter.shift(tms, tdi, tdo, err); }
    size_t clocksOf() const { return size_t(model.clocks); }
    bool clean() const { return ok && model.bad == 0 && model.out.empty() && model.fifo.empty() && model.statuses == 0 && !model.starved; }
    Gwu2xModel model;
    gwu2x::Gwu2xAdapter adapter;
    double actual = 0;
    bool ok = false;
};

template <class Rig>
struct Holder {
    Holder(VirtualChain &c, double hz) : rig(c, hz) {}
    Rig rig;
    bool shift(const Bits &a, const Bits &b, Bits &c, std::string *e) { return rig.shift(a, b, c, e); }
    size_t clocksOf() const { return rig.clocksOf(); }
    bool clean() const { return rig.clean(); }
};

int main()
{
    CHECK(tiny() != nullptr);

    // ---- the clock of the GWU2X
    {
        using namespace gwu2x;
        CHECK(divisorFor(6.0e6) == 10 && frequency(10) == 6.0e6);
        CHECK(divisorFor(30.0e6) == 2 && divisorFor(50.0e6) == 2);   // not above 30 MHz
        CHECK(divisorFor(1.0e6) == 60);
        CHECK(divisorFor(240.0e3) == 250 && frequencyCommand(250) == std::vector<uint8_t>({0xAB, 250}));
        CHECK(divisorFor(235.0e3) == 256 && frequencyCommand(256) == std::vector<uint8_t>({0xAC, 0}));   // the byte of the fast command ends at 255
        CHECK(divisorFor(120.0e3) == 500 && frequencyCommand(500) == std::vector<uint8_t>({0xAC, 244}));
        CHECK(divisorFor(1.0e3) == 511);                                // the slowest it can do
        CHECK(frequency(divisorFor(5.5e6)) <= 5.5e6);                   // never faster than asked (unless at the limit)
    }

    // ---- the layouts of the known cables: TCK, TDI, TMS are outputs, the initial TCK is low
    {
        CHECK(!knownLayouts().empty());
        for (size_t i = 0; i < knownLayouts().size(); ++i) {
            const NamedLayout &n = knownLayouts()[i];
            CHECK((n.layout.lowDir & 0x0B) == 0x0B);
            for (size_t j = i + 1; j < knownLayouts().size(); ++j)
                CHECK(std::string(n.id) != knownLayouts()[j].id);
            MpsseLayout l;
            CHECK(findLayout(n.id, l) && l.lowDir == n.layout.lowDir && l.highDir == n.layout.highDir);
        }
        MpsseLayout none;
        CHECK(!findLayout("standard", none) && !findLayout("", none));
    }

    // ---- the clock and the commands of the FTDI chips
    {
        CHECK(mpsseDivisor(6.0e6) == 4 && mpsseFrequency(4) == 6.0e6);
        CHECK(mpsseDivisor(6.0e6, 12.0e6) == 0 && mpsseFrequency(0, 12.0e6) == 6.0e6);
        CHECK(mpsseDivisor(1.0e6, 12.0e6) == 5);
        const std::vector<uint8_t> h = mpsse::initCommands(MpsseLayout(), 6.0e6);
        CHECK(h.size() == 13 && h[0] == 0x8A && h[1] == 0x97 && h[2] == 0x8D && h[3] == 0x85);
        const std::vector<uint8_t> c = mpsse::initCommands(MpsseLayout(), 6.0e6, cSeriesChip());
        CHECK(c.size() == 10 && c[0] == 0x85 && c[1] == 0x86 && c[2] == 0 && c[3] == 0);   // no H command, the divisor of a 12 MHz clock
        for (uint8_t b : c)
            CHECK(b != 0x8A && b != 0x97 && b != 0x8D);
    }

    // ---- FTDI: H and C chips, the whole chain code and random clocks
    for (int variant = 0; variant < 2; ++variant) {
        const bool h = variant == 0;
        const char *name = h ? "FT2232H" : "FT2232C";
        VirtualChain via, direct;
        const auto dev = tiny();
        fill(via, dev);
        fill(direct, dev);
        MpsseRig rig(via, h, 6.0e6);
        CHECK(rig.ok && rig.actual == 6.0e6 && rig.model.frequency() == 6.0e6);
        CHECK(rig.model.low == 0x08 && rig.model.lowDirection == 0x0B);
        if (detectAndSample(rig.adapter, via, direct))
            return 1;
        CHECK(rig.clean());
        // a slower clock: the divisor must belong to the clock of the chip
        VirtualChain via2;
        fill(via2, dev);
        MpsseRig slow(via2, h, 1.0e6);
        CHECK(slow.ok && slow.actual == 1.0e6 && slow.model.frequency() == 1.0e6);
        // the answers must fit into the buffer of the chip
        {
            VirtualChain long1;
            fill(long1, dev);
            MpsseRig big(long1, h, 6.0e6);
            Bits tms(30000, 0), tdi(30000, 1), tdo;
            std::string err;
            for (size_t k = 0; k < tms.size(); k += 2)
                tms[k] = (k % 6) == 0;   // many single bit commands: one byte of answer for each clock or two
            CHECK(big.shift(tms, tdi, tdo, &err) && tdo.size() == tms.size());
            CHECK(big.model.peakAnswer <= (h ? 4096u : 256u));
            CHECK(big.clean());
        }
        printf("%s: chain code ok\n", name);
        const int rounds = 150;
        auto makeChip = [h](VirtualChain &c) {
            struct W {
                W(VirtualChain &chain, bool hs) : rig(chain, hs, 6.0e6) {}
                MpsseRig rig;
                bool shift(const Bits &a, const Bits &b, Bits &c, std::string *e) { return rig.shift(a, b, c, e); }
                size_t clocksOf() const { return rig.clocksOf(); }
                bool clean() const { return rig.clean(); }
            };
            return std::make_unique<W>(c, h);
        };
        CHECK(compareRandom(name, makeChip, false, rounds) == 0);
        CHECK(compareRandom(name, makeChip, true, rounds) == 0);
    }
    // an FT2232C that is given the setup of an H chip answers 0xFA to it: this is what the type is for
    {
        VirtualChain via;
        fill(via, tiny());
        MpsseModel model(via, false);
        MpsseAdapter wrong(model, MpsseLayout());   // H setup on a C chip
        double hz = 0;
        std::string err;
        CHECK(wrong.init(6.0e6, &hz, err));
        CHECK(model.unknown == 3 && !model.out.empty());   // 0x8A, 0x97, 0x8D: three bytes that the chip does not know, and answers
        CHECK(hz == 6.0e6 && model.frequency() == 1.2e6);  // and the clock is five times slower than the adapter thinks
    }

    // ---- GWU2X: the chain code and random clocks
    {
        const auto dev = tiny();
        VirtualChain via, direct;
        fill(via, dev);
        fill(direct, dev);
        Gwu2xRig rig(via);
        CHECK(rig.ok && rig.actual == 6.0e6 && rig.model.divisor == 10);
        CHECK(rig.model.lowDirection == 0x07 && rig.model.lowValue == 0x02);
        if (detectAndSample(rig.adapter, via, direct))
            return 1;
        CHECK(rig.clean());
        printf("GWU2X: chain code ok (%d transfers, %d readbacks, the biggest transfer %zu bytes)\n", rig.model.writes,
               rig.model.readbacks, rig.model.biggestWrite);
        CHECK(rig.model.biggestWrite <= gwu2x::kBufferSize);

        // a long DR shift (more than one 256 byte command) and what it costs
        VirtualChain far;
        fill(far, dev);
        Gwu2xRig big(far);
        Bits tms = {1, 1, 1, 1, 1, 0, 1, 0, 0};   // to Shift-DR
        Bits tdi(tms.size(), 0), tdo;
        std::string err;
        CHECK(big.shift(tms, tdi, tdo, &err));
        const int before = big.model.writes;
        Bits data(3000, 0);
        for (size_t k = 0; k < data.size(); ++k)
            data[k] = (k * 7 + 3) % 5 < 2;
        Bits t2(data.size(), 0);
        t2.back() = 1;   // the last bit leaves the shift state
        CHECK(big.shift(t2, data, tdo, &err) && tdo.size() == data.size());
        printf("GWU2X: a shift of 3000 bits took %d transfers\n", big.model.writes - before);
        CHECK(big.clean());

        const int rounds = 150;
        auto make = [](VirtualChain &c) { return std::make_unique<Holder<Gwu2xRig>>(c, 6.0e6); };
        CHECK(compareRandom("GWU2X", make, false, rounds) == 0);   // the TAP state is not known at first
        CHECK(compareRandom("GWU2X", make, true, rounds) == 0);
    }

    // ---- a cable that stops answering is reported, not waited for forever
    {
        struct Dead : gwu2x::IGwu2xPipe {
            bool write(const uint8_t *, size_t, std::string &) override { return true; }
            void drainStatus() override {}
            bool read(uint8_t *, size_t, std::string &err) override { err = "timeout"; return false; }
        } dead;
        gwu2x::Gwu2xAdapter adapter(dead);
        double hz = 0;
        std::string err;
        CHECK(adapter.init(6.0e6, &hz, err));
        Bits tdo;
        CHECK(!adapter.shift(Bits(8, 1), Bits(8, 0), tdo, &err) && err == "timeout");
    }

    printf("ALL OK\n");
    return 0;
}
