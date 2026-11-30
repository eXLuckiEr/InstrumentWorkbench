// Run from the repo root:
//   g++ -std=c++17 -Wall -Wextra -Iplugins/device/jtag tools/jtagcore_test.cpp -o /tmp/jtagcore_test && /tmp/jtagcore_test
// Manual test, not part of CI: the vendor BSDL files are not kept in the repository (see tools/bsdl/README.md).
// Reads the real BSDL files of tools/bsdl (Zynq-7000, Cyclone V and its HPS, MachXO3, optionally Gowin GW2AR-18)
// and runs the chain code against a software model of a chain that is built from them.
#include "netnames.h"
#include "usbblaster.h"
#include "virtualchain.h"

#include <cstdio>
#include <deque>
#include <fstream>
#include <sstream>

#define CHECK(c) do{ if(!(c)){ printf("FAIL line %d: %s\n",__LINE__,#c); return 1;} }while(0)
using namespace jtag;

static std::string readFile(const std::string &p)
{
    std::ifstream f(p);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static std::shared_ptr<const Device> load(BsdlLibrary &lib, const std::string &name)
{
    std::string err;
    const std::string text = readFile("tools/bsdl/" + name);
    if (text.empty() || !lib.add(text, name, err)) {
        printf("cannot read %s: %s\n", name.c_str(), err.c_str());
        return nullptr;
    }
    return lib.entries().back().device;
}

// SAMPLE and PRELOAD often have the same code: the model names it by the first one in the file.
static bool sampling(const VirtualDevice &d) { return d.instruction() == "SAMPLE" || d.instruction() == "PRELOAD"; }

static std::string keyOf(const PinDef &p) { return p.index >= 0 ? p.port + "(" + std::to_string(p.index) + ")" : p.port; }

// Puts a known pattern on the pins of a model device and checks that the snapshot shows it.
static bool pinPattern(VirtualDevice &vd, const std::vector<PinDef> &defs, int salt)
{
    for (size_t i = 0; i < defs.size(); ++i) {
        if (defs[i].cellIn >= 0)
            vd.setLevel(keyOf(defs[i]), int((i + salt) % 3 == 0));
        if (defs[i].cellCtl >= 0 || defs[i].alwaysDriven)
            vd.setDriven(keyOf(defs[i]), (i + salt) % 5 == 0, int((i + salt) % 2));
    }
    return true;
}

static int checkPins(const std::vector<PinDef> &defs, const Bits &cells, int salt, int &checked)
{
    for (size_t i = 0; i < defs.size(); ++i) {
        const PinState s = readPin(defs[i], cells);
        if (defs[i].cellIn >= 0) {
            if (s.level != int((i + salt) % 3 == 0)) {
                printf("pin %s: level %d\n", keyOf(defs[i]).c_str(), s.level);
                return 1;
            }
        }
        if (defs[i].cellCtl >= 0 && (defs[i].disval == '0' || defs[i].disval == '1')) {
            const bool wantDriven = (i + salt) % 5 == 0;
            if (s.driving != wantDriven) {
                printf("pin %s: driving %d, expected %d\n", keyOf(defs[i]).c_str(), s.driving, wantDriven);
                return 1;
            }
            if (wantDriven && defs[i].cellOut >= 0 && s.outValue != int((i + salt) % 2)) {
                printf("pin %s: out %d\n", keyOf(defs[i]).c_str(), s.outValue);
                return 1;
            }
        }
        ++checked;
    }
    return 0;
}


// ---------------- a model of the USB-Blaster (II) in front of a VirtualChain: it understands the bytes of the protocol
using namespace jtag::blaster;

struct BlasterModel : IBlasterPipe {
    VirtualChain &chain;
    bool needCopy;
    int tms = 0, tdi = 0, tck = 0;
    int shiftLeft = 0;
    bool shiftRead = false;
    size_t headerPacket = 0;
    std::deque<uint8_t> pending, ready;
    bool badPacket = false;
    size_t bytesWritten = 0;
    BlasterModel(VirtualChain &c, bool copy) : chain(c), needCopy(copy) {}

    int clockOnce(int m, int d)
    {
        Bits out;
        chain.shift(Bits{uint8_t(m)}, Bits{uint8_t(d)}, out, nullptr);
        return out[0] & 1;
    }
    bool write(const uint8_t *data, size_t n, std::string &) override
    {
        bytesWritten += n;
        for (size_t i = 0; i < n; ++i) {
            const uint8_t b = data[i];
            if (shiftLeft > 0) {
                if (i / kPacket != headerPacket)
                    badPacket = true;   // the data of a header left its USB packet
                uint8_t tdoByte = 0;
                for (int k = 0; k < 8; ++k)
                    tdoByte = uint8_t(tdoByte | (clockOnce(tms, (b >> k) & 1) << k));
                if (shiftRead)
                    (needCopy ? pending : ready).push_back(tdoByte);
                --shiftLeft;
            } else if (b == kCopyTdo) {
                while (!pending.empty()) {
                    ready.push_back(pending.front());
                    pending.pop_front();
                }
            } else if (b & kShift) {
                shiftLeft = b & 0x3F;
                shiftRead = (b & kRead) != 0;
                headerPacket = i / kPacket;
            } else {
                const int newTck = b & kTck;
                tms = (b >> 1) & 1;
                tdi = (b >> 4) & 1;
                if (!tck && newTck) {
                    const int level = clockOnce(tms, tdi);
                    if (b & kRead)
                        (needCopy ? pending : ready).push_back(uint8_t(level));
                }
                tck = newTck;
            }
        }
        return true;
    }
    bool read(uint8_t *data, size_t n, std::string &err) override
    {
        if (ready.size() < n) {
            err = "the cable did not answer (a missing 0x5F?)";
            return false;
        }
        for (size_t i = 0; i < n; ++i) {
            data[i] = ready.front();
            ready.pop_front();
        }
        return true;
    }
};

static std::string hexRecord(uint8_t type, uint16_t addr, const std::vector<uint8_t> &data)
{
    std::vector<uint8_t> r = {uint8_t(data.size()), uint8_t(addr >> 8), uint8_t(addr & 0xFF), type};
    r.insert(r.end(), data.begin(), data.end());
    uint8_t sum = 0;
    for (uint8_t b : r)
        sum = uint8_t(sum + b);
    r.push_back(uint8_t(0x100 - sum));
    std::string s = ":";
    char buf[4];
    for (uint8_t b : r) {
        snprintf(buf, sizeof buf, "%02X", b);
        s += buf;
    }
    return s + "\n";
}

int main()
{
    // Without the BSDL files the test cannot run: say so instead of failing somewhere in the middle.
    {
        std::string missing;
        for (const char *n : {"XC7Z020_CLG484.bsdl", "CYCLONE_V_5CSEMA5F31.bsdl", "LCMXO3LF_9400C_XXBG256.bsdl"})
            if (readFile(std::string("tools/bsdl/") + n).empty())
                missing += std::string("\n  tools/bsdl/") + n;
        if (!missing.empty()) {
            printf("The BSDL files are missing (run from the repo root, see tools/bsdl/README.md):%s\n", missing.c_str());
            return 2;
        }
    }
    // ---------------- TAP
    CHECK(nextState(TapState::Reset, false) == TapState::Idle);
    CHECK(nextState(TapState::SelectIR, true) == TapState::Reset);
    for (int a = 0; a < 16; ++a)
        for (int b = 0; b < 16; ++b) {
            TapState s = TapState(a);
            for (uint8_t tms : tmsPath(TapState(a), TapState(b)))
                s = nextState(s, tms != 0);
            CHECK(s == TapState(b));
        }
    CHECK(tmsPath(TapState::Idle, TapState::ShiftDR).size() == 3);
    CHECK(tmsPath(TapState::Idle, TapState::ShiftIR).size() == 4);
    CHECK(tmsPath(TapState::ShiftDR, TapState::ShiftDR).empty());

    // ---------------- net names from the constraint files
    {
        CHECK(netFormatOf("board.XDC") == NetFormat::Xdc && netFormatOf("a/b.qsf") == NetFormat::Qsf && netFormatOf("x.lpf") == NetFormat::Lpf);
        CHECK(netFormatOf("x.txt") == NetFormat::Unknown && netFormatOf("noext") == NetFormat::Unknown);
        CHECK(netFormatOfMaker(0x049) == NetFormat::Xdc && netFormatOfMaker(0x06E) == NetFormat::Qsf && netFormatOfMaker(0x021) == NetFormat::Lpf);
        CHECK(netFormatOfMaker(0x23B) == NetFormat::Unknown);

        const std::string xdc =
            "# the board\n"
            "set_property PACKAGE_PIN T22 [get_ports {led[0]}]   ;# green\n"
            "set_property -dict {PACKAGE_PIN U22 IOSTANDARD LVCMOS33} [get_ports led1]\n"
            "set_property -dict { PACKAGE_PIN V22 IOSTANDARD LVCMOS33 \\\n"
            "    PULLUP true } [get_ports -quiet {btn[2]}]\n"
            "set_property IOSTANDARD LVCMOS33 [get_ports led1]\n"            // no pin: skipped
            "create_clock -period 10 [get_ports clk]\n"                       // no pin: skipped
            "set_property PACKAGE_PIN Y9 [get_ports \"clk\"]\n"
            "set_property PACKAGE_PIN T22 [get_ports dup]\n";                 // the ball was used: the first stays
        std::map<std::string, std::string> n = parseNets(xdc, NetFormat::Xdc);
        CHECK(n.size() == 4);
        CHECK(n["T22"] == "led[0]" && n["U22"] == "led1" && n["V22"] == "btn[2]" && n["Y9"] == "clk");

        const std::string qsf =
            "set_global_assignment -name DEVICE 5CSEMA5F31C6\n"
            "set_location_assignment PIN_AF14 -to CLOCK_50\n"
            "set_location_assignment PIN_V16 -to LEDR[0]\n"
            "set_location_assignment pin_ab12 -to \"SW[3]\"\n"
            "set_instance_assignment -name IO_STANDARD \"3.3-V LVTTL\" -to CLOCK_50\n";
        n = parseNets(qsf, NetFormat::Qsf);
        CHECK(n.size() == 3 && n["AF14"] == "CLOCK_50" && n["V16"] == "LEDR[0]" && n["AB12"] == "SW[3]");

        const std::string lpf =
            "BLOCK RESETPATHS ;\n"
            "LOCATE COMP \"led_0\" SITE \"A5\" ;\n"
            "LOCATE COMP \"clk\" SITE \"C8\";\n"
            "IOBUF PORT \"led_0\" IO_TYPE=LVCMOS33 ;\n"
            "locate comp \"rx\" site \"17\";\n";
        n = parseNets(lpf, NetFormat::Lpf);
        CHECK(n.size() == 3 && n["A5"] == "led_0" && n["C8"] == "clk" && n["17"] == "rx");

        CHECK(parseNets(xdc, NetFormat::Qsf).empty() && parseNets("", NetFormat::Xdc).empty() && parseNets(xdc, NetFormat::Unknown).empty());
    }

    // ---------------- BSDL files
    BsdlLibrary lib;
    const auto zynq = load(lib, "XC7Z020_CLG484.bsdl");
    const auto cyc = load(lib, "CYCLONE_V_5CSEMA5F31.bsdl");
    // The file of the ARM debug port is optional (the application knows the port without it).
    std::shared_ptr<const Device> hps;
    {
        std::string herr;
        const std::string htext = readFile("tools/bsdl/CYCLONE_V_5CSEMA5F31_HPS.bsdl");
        if (!htext.empty() && lib.add(htext, "hps", herr))
            hps = lib.entries().back().device;
        else
            hps = BsdlLibrary().find(0x4BA00477u).device;   // the built in one
    }
    const auto xo3 = load(lib, "LCMXO3LF_9400C_XXBG256.bsdl");
    CHECK(zynq && cyc && hps && xo3);

    CHECK(zynq->irLength == 6 && zynq->boundaryLength == 1077 && zynq->opcode("sample") == "000001" && zynq->opcode("BYPASS") == "111111");
    CHECK(zynq->package == "clg484" && zynq->irCapture == "XXXX01" && zynq->hasBoundary());
    CHECK(zynq->matchesIdcode(0x23727093u) && zynq->matchesIdcode(0x03727093u) && !zynq->matchesIdcode(0x23727094u));
    CHECK(zynq->ball("PS_MIO0") != "" && zynq->ball("CFGBVS_T13") == "T13");
    CHECK(zynq->ports.at("GND").vector && zynq->pins.at("GND").size() == 63 && zynq->ball("GND", 1) == "A5" && zynq->ball("GND", 63) != "");
    CHECK(zynq->tckMaxHz == 66.0e6);
    CHECK(zynq->cells[1].func == CellFunc::Output3 && zynq->cells[1].ccell == 0 && zynq->cells[1].disval == '1');
    CHECK(zynq->cells[0].func == CellFunc::ControlR && zynq->cells[0].port.empty());

    CHECK(cyc->irLength == 10 && cyc->boundaryLength == 1485 && cyc->opcode("SAMPLE") == "0000000101" && cyc->irCapture == "0101010101");
    CHECK(cyc->matchesIdcode(0x02D120DDu) && !cyc->matchesIdcode(0x23727093u));
    CHECK(cyc->package == "fbga896" && cyc->ball("IOAE12") == "AE12");

    CHECK(hps->irLength == 4 && !hps->hasBoundary() && hps->matchesIdcode(0x4BA00477u) && hps->opcode("IDCODE") == "1110");

    CHECK(xo3->irLength == 8 && xo3->boundaryLength == 760 && xo3->opcode("SAMPLE") == "00011100" && xo3->opcode("PRELOAD") == "00011100");
    CHECK(xo3->matchesIdcode(0x612BE043u) && xo3->package == "cabga256" && xo3->ball("PL2C") == "B1");
    CHECK(xo3->cells[759].func == CellFunc::Bidir && xo3->cells[759].port == "PT9A" && xo3->cells[759].ccell == 758 && xo3->cells[759].disval == '1');

    // Gowin GW2AR-18: the ports are declared in upper case and named in lower case in the boundary register,
    // the balls are pin numbers, SAMPLE and PRELOAD share a code.
    {
        std::string gerr;
        const std::string gtext = readFile("tools/bsdl/gw2ar_18_qn88.bsdl");
        if (!gtext.empty()) {
            CHECK(lib.add(gtext, "gw2ar", gerr));
            const auto gw = lib.entries().back().device;
            CHECK(gw->irLength == 8 && gw->boundaryLength == 760 && gw->opcode("EXTEST") == "00000100" && gw->opcode("PRELOAD") == gw->opcode("SAMPLE"));
            CHECK(gw->matchesIdcode(0x0000081Bu) && gw->package == "qn88");
            CHECK(gw->cells[759].func == CellFunc::Bidir && gw->cells[759].port == "IOR29A" && gw->ball("IOR29A") != "");
            const std::vector<PinDef> gdefs = buildPinDefs(*gw);
            CHECK(gdefs.size() == 62);
            for (const PinDef &pd : gdefs)
                CHECK(!pd.ball.empty() && pd.cellIn >= 0 && pd.canDrive());
        }
    }

    // the pin definitions group the cells of one pin
    const std::vector<PinDef> zdefs = buildPinDefs(*zynq), cdefs = buildPinDefs(*cyc), xdefs = buildPinDefs(*xo3);
    CHECK(zdefs.size() > 300 && cdefs.size() > 400 && xdefs.size() == 203);
    CHECK(buildPinDefs(*hps).empty());

    // the file lookup by IDCODE, the ARM port without a file
    CHECK(lib.find(0x23727093u).device == zynq && lib.find(0x02D120DDu).device == cyc && lib.find(0x612BE043u).device == xo3);
    CHECK(lib.find(0x4BA00477u).device && lib.find(0x4BA00477u).device->matchesIdcode(0x4BA00477u));
    CHECK(lib.find(0x12345677u).device == nullptr);
    CHECK(splitIdcode(0x23727093u).manufacturer == 0x049 && std::string(manufacturerName(0x049)) == "Xilinx");
    {
        BsdlLibrary empty;
        const auto e = empty.find(0x4BA00477u);   // a Cortex-A9 debug port
        CHECK(e.device && e.device->irLength == 4 && !e.device->hasBoundary());
    }

    // ---------------- the parser on small hand written files
    {
        const char *src =
            "entity TINY is\n generic (PHYSICAL_PIN_MAP : string := \"PKG2\");\n"
            " port (A, B : inout bit; D : in bit_vector (3 downto 0); VCC : linkage bit_vector (1 to 2); TCK : in bit);\n"
            "attribute PIN_MAP of TINY : entity is PHYSICAL_PIN_MAP;\n"
            "constant PKG1 : PIN_MAP_STRING := \"A:X1, B:X2, D:(Y3,Y2,Y1,Y0), VCC:(P1,P2), TCK:T1\";\n"
            "constant PKG2 : PIN_MAP_STRING := \"A:K1,\" & \"B:K2, D:(M3,\" & \"M2,M1,M0), VCC:(Q1,Q2), TCK:T9\"; -- two packages\n"
            "attribute INSTRUCTION_LENGTH of TINY : entity is 4;\n"
            "attribute INSTRUCTION_OPCODE of TINY : entity is \"BYPASS (1111), \" & -- a comment; with a semicolon\n"
            "  \"SAMPLE (0001), PRELOAD (0001, 0010), \" & \"IDCODE (1110)\";\n"
            "attribute INSTRUCTION_CAPTURE of TINY : entity is \"0001\";\n"
            "attribute IDCODE_REGISTER of TINY : entity is \"0001\" & \"0000000000000000\" & \"00000000101\" & \"1\";\n"
            "attribute BOUNDARY_LENGTH of TINY : entity is 7;\n"
            "attribute BOUNDARY_REGISTER of TINY : entity is\n"
            " \"0 (BC_1, *, controlr, 1),\" &\n \"1 (BC_1, A, bidir, X, 0, 1, Z),\" &\n \"2 (BC_1, D(3), input, X),\" &\n"
            " \"3 (BC_1, D(0), input, X),\" &\n \"4 (BC_1, B, output2, X),\" &\n \"5 (BC_1, *, internal, X),\" &\n \"6 (BC_1, TCK, clock, X)\";\n"
            "end TINY;\n";
        Device d;
        std::string err;
        CHECK(parseBsdl(src, d, err));
        CHECK(d.entity == "TINY" && d.package == "pkg2" && d.irLength == 4 && d.boundaryLength == 7);
        CHECK(d.ball("A") == "K1" && d.ball("B") == "K2" && d.ball("TCK") == "T9");
        CHECK(d.ports.at("D").vector && d.ports.at("D").left == 3 && d.ports.at("D").right == 0);
        CHECK(d.ball("D", 3) == "M3" && d.ball("D", 0) == "M0" && d.ball("D", 4) == "");   // downto: the first ball is bit 3
        CHECK(d.ball("VCC", 2) == "Q2");
        CHECK(d.opcode("PRELOAD") == "0001" && d.instructions.size() == 4);
        CHECK(d.matchesIdcode(0x1000000Bu) && !d.matchesIdcode(0x1000000Au));
        CHECK(d.cells[2].port == "D" && d.cells[2].portIndex == 3 && d.cells[3].portIndex == 0);
        CHECK(d.cells[1].func == CellFunc::Bidir && d.cells[1].ccell == 0 && d.cells[6].func == CellFunc::Clock);
        const std::vector<PinDef> defs = buildPinDefs(d);
        CHECK(defs.size() == 5 && defs[0].port == "A" && defs[0].cellIn == 1 && defs[0].cellCtl == 0);   // A, D(3), D(0), B, TCK
        Bits cells = {1, 1, 0, 1, 1, 0, 0};   // the control cell is 1 = the disable value of A: A is not driven
        CHECK(!readPin(defs[0], cells).driving && readPin(defs[0], cells).level == 1);
        cells[0] = 0;
        CHECK(readPin(defs[0], cells).driving);
        CHECK(readPin(defs[3], cells).driving && readPin(defs[3], cells).level == 1);   // B: output2 only, level = what it drives
        CHECK(readPin(defs[1], cells).level == 0 && readPin(defs[2], cells).level == 1);

        std::string e2;
        CHECK(!parseBsdl("entity X is\nend X;\n", d, e2) && !e2.empty());
        std::string bad = src;
        bad.replace(bad.find("is 7;"), 5, "is 8;");
        CHECK(!parseBsdl(bad, d, e2) && e2.find("BOUNDARY_LENGTH") != std::string::npos);
        std::string noBr = src;
        noBr.replace(noBr.find("BOUNDARY_REGISTER"), 17, "SOMETHING_ELSE___");
        CHECK(!parseBsdl(noBr, d, e2));
    }

    // ---------------- Zynq chain: ARM debug port + PL, read with SAMPLE
    {
        VirtualChain model;
        const auto dap = std::make_shared<const Device>(makeArmDap());
        model.add(dap, 0x4BA00477u);                       // device 0, closest to TDO
        VirtualDevice &pl = model.add(zynq, 0x23727093u);  // device 1
        pinPattern(pl, zdefs, 1);

        Chain chain(model);
        Detected det;
        std::string err;
        CHECK(chain.detect(det, err));
        CHECK(det.size() == 2 && det.hasId[0] && det.id[0] == 0x4BA00477u && det.id[1] == 0x23727093u);

        std::vector<ChainDevice> devs;
        for (size_t i = 0; i < det.size(); ++i) {
            ChainDevice d;
            d.hasId = det.hasId[i];
            d.idcode = det.id[i];
            const BsdlLibrary::Entry e = lib.find(det.id[i]);
            d.bsdl = e.device;
            d.source = e.source;
            devs.push_back(d);
        }
        CHECK(devs[0].bsdl && devs[0].bsdl->matchesIdcode(0x4BA00477u) && devs[1].bsdl == zynq);   // the HPS file describes the ARM port here
        int total = 0;
        CHECK(chain.measureIr(total, err) && total == 4 + 6);
        CHECK(chain.checkIrCapture(devs, err));

        std::vector<Bits> cells;
        CHECK(chain.sample(devs, cells, err));
        CHECK(cells.size() == 2 && cells[0].empty() && cells[1].size() == 1077);
        int checked = 0;
        CHECK(checkPins(zdefs, cells[1], 1, checked) == 0 && checked == int(zdefs.size()));
        CHECK(sampling(model.device(1)) && model.device(0).instruction() == "BYPASS");

        // a second read does not load the instruction again; the pins moved
        const size_t before = model.clocks();
        pinPattern(pl, zdefs, 2);
        CHECK(chain.sample(devs, cells, err));
        const size_t oneRead = model.clocks() - before;
        CHECK(oneRead < 1077 + 1 + 20);
        checked = 0;
        CHECK(checkPins(zdefs, cells[1], 2, checked) == 0);
    }

    // ---------------- EXTEST: driving a pin, the plan of changes, leaving
    {
        VirtualChain model;
        const auto dap = std::make_shared<const Device>(makeArmDap());
        model.add(dap, 0x4BA00477u);
        VirtualDevice &pl = model.add(zynq, 0x23727093u);
        pinPattern(pl, zdefs, 1);
        Chain chain(model);
        Detected det;
        std::string err;
        CHECK(chain.detect(det, err));
        std::vector<ChainDevice> devs(det.size());
        for (size_t i = 0; i < det.size(); ++i) {
            devs[i].hasId = det.hasId[i];
            devs[i].idcode = det.id[i];
            const BsdlLibrary::Entry e = lib.find(det.id[i]);
            devs[i].bsdl = e.device;
            devs[i].source = e.source;
        }
        std::vector<Bits> cells;
        CHECK(chain.sample(devs, cells, err));
        const Bits image = cells[1];

        // a pin that can be driven and is not driven now; a pin that cannot be driven at all
        size_t a = zdefs.size(), none = zdefs.size();
        for (size_t i = 0; i < zdefs.size(); ++i) {
            if (a == zdefs.size() && zdefs[i].canDrive() && !zdefs[i].alwaysDriven && driveText(zdefs[i], image) == "Z")
                a = i;
            if (none == zdefs.size() && !zdefs[i].canDrive())
                none = i;
        }
        CHECK(a < zdefs.size() && none < zdefs.size());
        Bits bad = image;
        CHECK(!applyMode(zdefs[none], PinMode::Drive1, bad, err) && bad == image);
        CHECK(applyMode(zdefs[none], PinMode::Keep, bad, err));

        Bits want = image;
        CHECK(applyMode(zdefs[a], PinMode::Drive1, want, err));
        const std::vector<PlanItem> plan = planChanges(zdefs, image, want);
        bool found = false;
        for (const PlanItem &it : plan)
            if (it.pin == a && it.before == "Z" && it.after == "1")
                found = true;
        CHECK(found);

        CHECK(!chain.inExtest() && !model.device(1).inExtest());
        CHECK(!chain.extestScan(devs, want, cells, err));                 // not on yet
        Bits shortImage = want;
        shortImage.pop_back();
        CHECK(!chain.extestEnter(devs, 1, shortImage, cells, err) && !model.device(1).inExtest());   // nothing was touched
        CHECK(!chain.extestEnter(devs, 0, want, cells, err));             // the ARM port has no boundary register
        CHECK(chain.extestEnter(devs, 1, want, cells, err));
        CHECK(chain.inExtest() && model.device(1).inExtest() && model.device(0).instruction() == "BYPASS");
        CHECK(model.device(1).extestOutput(keyOf(zdefs[a])) == 1);

        // every pin that is not in the plan does what it did before
        for (size_t i = 0; i < zdefs.size(); ++i) {
            if (!zdefs[i].canDrive())
                continue;
            bool inPlan = false;
            for (const PlanItem &it : plan)
                inPlan = inPlan || it.pin == i;
            if (inPlan)
                continue;
            const std::string was = driveText(zdefs[i], image);
            const int now = model.device(1).extestOutput(keyOf(zdefs[i]));
            if ((was == "Z" && now != -1) || (was == "0" && now != 0) || (was == "1" && now != 1)) {
                printf("pin %s changed: %s -> %d\n", keyOf(zdefs[i]).c_str(), was.c_str(), now);
                return 1;
            }
        }

        // while it is on the inputs are still read, and a new image changes the pins
        pl.setLevel(keyOf(zdefs[0]), 1);
        CHECK(chain.extestScan(devs, want, cells, err) && cells[1].size() == 1077);
        if (zdefs[0].cellIn >= 0)
            CHECK(readPin(zdefs[0], cells[1]).level == 1);
        Bits hiz = want;
        CHECK(applyMode(zdefs[a], PinMode::HiZ, hiz, err));
        CHECK(chain.extestScan(devs, hiz, cells, err));
        CHECK(model.device(1).extestOutput(keyOf(zdefs[a])) == -1);
        Bits low = hiz;
        CHECK(applyMode(zdefs[a], PinMode::Drive0, low, err));
        CHECK(chain.extestScan(devs, low, cells, err));
        CHECK(model.device(1).extestOutput(keyOf(zdefs[a])) == 0);

        // leaving: the TAP is reset, the logic has its pins back, SAMPLE works again
        CHECK(chain.extestLeave(err));
        CHECK(!chain.inExtest() && !model.device(1).inExtest());
        CHECK(model.device(1).extestOutput(keyOf(zdefs[a])) == -1);
        pinPattern(pl, zdefs, 1);
        CHECK(chain.sample(devs, cells, err));
        int checked = 0;
        CHECK(checkPins(zdefs, cells[1], 1, checked) == 0);

        // a failure of the adapter ends it too (the next scan starts with a reset)
        CHECK(chain.extestEnter(devs, 1, want, cells, err) && chain.inExtest());
        model.breakTdo(1);
        chain.forget();
        CHECK(chain.extestLeave(err) || true);
        model.breakTdo(-1);
        CHECK(!chain.inExtest());
    }

    // a bidir cell (MachXO3, one cell is the input and the output data) can be driven too
    {
        VirtualChain model;
        VirtualDevice &lat = model.add(xo3, 0x612BE043u);
        pinPattern(lat, xdefs, 3);
        Chain chain(model);
        std::vector<ChainDevice> devs(1);
        devs[0].hasId = true;
        devs[0].idcode = 0x612BE043u;
        devs[0].bsdl = xo3;
        std::string err;
        std::vector<Bits> cells;
        CHECK(chain.sample(devs, cells, err));
        size_t b = xdefs.size();
        for (size_t i = 0; i < xdefs.size(); ++i)
            if (xdefs[i].cellBidir >= 0 && xdefs[i].cellOut < 0 && xdefs[i].canDrive() && driveText(xdefs[i], cells[0]) == "Z") {
                b = i;
                break;
            }
        CHECK(b < xdefs.size() && xdefs[b].cellWrite == xdefs[b].cellBidir);
        Bits want = cells[0];
        CHECK(applyMode(xdefs[b], PinMode::Drive1, want, err));
        CHECK(want[size_t(xdefs[b].cellBidir)] == 1);
        CHECK(chain.extestEnter(devs, 0, want, cells, err));
        CHECK(lat.extestOutput(keyOf(xdefs[b])) == 1);
        CHECK(chain.extestLeave(err) && lat.extestOutput(keyOf(xdefs[b])) == -1);
    }


    // ---------------- USB-Blaster (II): the same chain through the bytes of the protocol
    {
        using namespace blaster;
        // 1. detect, measure, read, with and without the 0x5F command
        for (int variant = 0; variant < 2; ++variant) {
            const bool copy = variant == 0;
            VirtualChain chainModel;
            const auto dap = std::make_shared<const Device>(makeArmDap());
            chainModel.add(dap, 0x4BA00477u);
            VirtualDevice &pl = chainModel.add(zynq, 0x23727093u);
            pinPattern(pl, zdefs, 1);
            BlasterModel pipe(chainModel, copy);
            BlasterAdapter adapter(pipe, copy);
            std::string err;
            CHECK(adapter.init(err));
            CHECK(chainModel.clocks() == 0);   // the idle packet clocks nothing

            Chain chain(adapter);
            Detected det;
            CHECK(chain.detect(det, err));
            CHECK(det.size() == 2 && det.id[0] == 0x4BA00477u && det.id[1] == 0x23727093u);
            std::vector<ChainDevice> devs(det.size());
            for (size_t i = 0; i < det.size(); ++i) {
                devs[i].hasId = det.hasId[i];
                devs[i].idcode = det.id[i];
                const BsdlLibrary::Entry e = lib.find(det.id[i]);
                devs[i].bsdl = e.device;
                devs[i].source = e.source;
            }
            int total = 0;
            CHECK(chain.measureIr(total, err) && total == 10);
            CHECK(chain.checkIrCapture(devs, err));
            std::vector<Bits> cells;
            CHECK(chain.sample(devs, cells, err));
            int checked = 0;
            CHECK(cells[1].size() == 1077 && checkPins(zdefs, cells[1], 1, checked) == 0);
            CHECK(!pipe.badPacket);
        }
        // a cable that needs 0x5F, driven without it, says so instead of returning garbage
        {
            VirtualChain chainModel;
            chainModel.add(zynq, 0x23727093u);
            BlasterModel pipe(chainModel, true);
            BlasterAdapter adapter(pipe, false);
            Chain chain(adapter);
            Detected det;
            std::string err;
            CHECK(!chain.detect(det, err) && !err.empty());
        }
        // 2. the same random clocks through the adapter and straight into a model: the same TDO
        {
            VirtualChain a, b;
            for (VirtualChain *c : {&a, &b}) {
                c->add(std::make_shared<const Device>(makeArmDap()), 0x4BA00477u);
                pinPattern(c->add(zynq, 0x23727093u), zdefs, 4);
            }
            BlasterModel pipe(a, true);
            BlasterAdapter adapter(pipe, true);
            unsigned seed = 12345;
            auto rnd = [&seed] { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7FFF; };
            for (int round = 0; round < 300; ++round) {
                Bits tms, tdi;
                const int pieces = 1 + int(rnd() % 4);
                for (int p = 0; p < pieces; ++p) {
                    if (rnd() % 3 == 0) {   // a long run with TMS low: byte-shift mode
                        const size_t len = 16 + rnd() % 300;
                        for (size_t k = 0; k < len; ++k) {
                            tms.push_back(0);
                            tdi.push_back(uint8_t(rnd() & 1));
                        }
                    } else {
                        const size_t len = 1 + rnd() % 40;
                        for (size_t k = 0; k < len; ++k) {
                            tms.push_back(uint8_t(rnd() % 4 == 0));
                            tdi.push_back(uint8_t(rnd() & 1));
                        }
                    }
                }
                if (rnd() % 5 == 0) {   // now and then get to Shift-DR and stay there with a long run
                    for (uint8_t v : {1, 0, 0}) {
                        tms.push_back(v);
                        tdi.push_back(0);
                    }
                    for (int k = 0; k < 400; ++k) {
                        tms.push_back(0);
                        tdi.push_back(uint8_t(rnd() & 1));
                    }
                }
                Bits viaCable, direct;
                std::string err;
                CHECK(adapter.shift(tms, tdi, viaCable, &err));
                CHECK(b.shift(tms, tdi, direct, nullptr));
                if (viaCable != direct) {
                    printf("round %d: TDO differs (%zu clocks)\n", round, tms.size());
                    return 1;
                }
            }
            CHECK(!pipe.badPacket);
        }
        // 3. leaving the cable: one zero byte
        {
            VirtualChain c;
            BlasterModel pipe(c, true);
            BlasterAdapter adapter(pipe, true);
            std::string err;
            CHECK(adapter.release(err) && pipe.bytesWritten == 1);
        }
        // 4. the firmware file
        {
            std::vector<HexSection> sections;
            std::string err;
            const std::string good = hexRecord(0x00, 0x0000, {1, 2, 3, 4}) + hexRecord(0x00, 0x0004, {5, 6}) + hexRecord(0x00, 0x1000, {9})
                                     + hexRecord(0x04, 0, {0, 0}) + hexRecord(0x01, 0, {});
            CHECK(parseIntelHex(good, sections, err));
            CHECK(sections.size() == 2 && sections[0].address == 0 && sections[0].data.size() == 6 && sections[0].data[5] == 6);   // the first two records are one run
            CHECK(sections[1].address == 0x1000 && sections[1].data.size() == 1);
            CHECK(hexFitsFx2(sections, err));
            // the extended address moves the data
            const std::string moved = hexRecord(0x04, 0, {0x00, 0x01}) + hexRecord(0x00, 0x0010, {7}) + hexRecord(0x01, 0, {});
            CHECK(parseIntelHex(moved, sections, err) && sections[0].address == 0x10010);
            CHECK(!hexFitsFx2(sections, err) && err.find("outside") != std::string::npos);
            std::string badSum = hexRecord(0x00, 0, {1, 2});
            badSum[badSum.size() - 3] = badSum[badSum.size() - 3] == '0' ? '1' : '0';   // spoil the checksum
            CHECK(!parseIntelHex(badSum, sections, err) && err.find("checksum") != std::string::npos);
            CHECK(!parseIntelHex("hello\n", sections, err));
            CHECK(!parseIntelHex("", sections, err));
            // the file of Quartus: comment lines at the start and commented-out records
            {
                const std::string r = hexRecord(0x00, 0x0010, {1, 2});
                CHECK(parseIntelHex("# blaster_6810.hex\n# Version = 1.42\n" + r + "#" + hexRecord(0x00, 0x0040, {9}) + hexRecord(0x01, 0, {}), sections, err));
                CHECK(sections.size() == 1 && sections[0].address == 0x10 && sections[0].data.size() == 2);
            }
            // a CRLF file with a blank line
            CHECK(parseIntelHex(hexRecord(0x00, 0, {1}).substr(0, hexRecord(0x00, 0, {1}).size() - 1) + "\r\n\r\n", sections, err));
        }
    }

    // ---------------- Cyclone V SoC (FPGA + HPS) and MachXO3, a device without IDCODE
    {
        VirtualChain model;
        VirtualDevice &fpga = model.add(cyc, 0x02D120DDu);
        model.add(hps, 0x4BA00477u);
        VirtualDevice &lat = model.add(xo3, 0x612BE043u);
        auto plain = std::make_shared<Device>();   // a CPLD that has no IDCODE and no boundary register
        plain->entity = "PLAIN";
        plain->irLength = 5;
        plain->irCapture = "XXX01";
        plain->instructions = {{"BYPASS", {"11111"}}};
        model.add(plain, 0, false);
        pinPattern(fpga, cdefs, 0);
        pinPattern(lat, xdefs, 3);

        Chain chain(model);
        Detected det;
        std::string err;
        CHECK(chain.detect(det, err));
        CHECK(det.size() == 4 && det.id[0] == 0x02D120DDu && det.id[1] == 0x4BA00477u && det.id[2] == 0x612BE043u && !det.hasId[3]);

        std::vector<ChainDevice> devs(4);
        for (size_t i = 0; i < 4; ++i) {
            devs[i].hasId = det.hasId[i];
            devs[i].idcode = det.id[i];
            const BsdlLibrary::Entry e = lib.find(det.id[i]);
            devs[i].bsdl = e.device;
        }
        CHECK(!devs[3].bsdl);
        CHECK(!chain.checkIrCapture(devs, err));   // the length of the last one is not known
        int total = 0;
        CHECK(chain.measureIr(total, err) && total == 10 + 4 + 8 + 5);
        devs[3].manualIr = total - (10 + 4 + 8);   // the only unknown device takes what is left
        CHECK(devs[3].manualIr == 5);
        CHECK(chain.checkIrCapture(devs, err));

        std::vector<Bits> cells;
        CHECK(chain.sample(devs, cells, err));
        CHECK(cells.size() == 4 && cells[0].size() == 1485 && cells[1].empty() && cells[2].size() == 760 && cells[3].empty());
        int n1 = 0, n2 = 0;
        CHECK(checkPins(cdefs, cells[0], 0, n1) == 0 && n1 == int(cdefs.size()));
        CHECK(checkPins(xdefs, cells[2], 3, n2) == 0 && n2 == int(xdefs.size()));
        CHECK(sampling(fpga) && sampling(lat) && model.device(3).instruction() == "BYPASS");

        // a wrong file for a device is caught by the instruction capture check
        std::vector<ChainDevice> wrong = devs;
        wrong[0].bsdl = zynq;   // 6 bits instead of 10
        CHECK(!chain.checkIrCapture(wrong, err));
        std::vector<ChainDevice> swapped = devs;
        swapped[0].bsdl = xo3;   // 8 bits instead of 10, capture XXXXXX01
        swapped[2].bsdl = cyc;
        CHECK(!chain.checkIrCapture(swapped, err));
    }

    // ---------------- no cable
    {
        VirtualChain model;
        model.add(zynq, 0x23727093u);
        Chain chain(model);
        Detected det;
        std::string err;
        model.breakTdo(1);
        CHECK(!chain.detect(det, err) && err.find("stuck at 1") != std::string::npos);
        model.breakTdo(0);
        CHECK(!chain.detect(det, err) && err.find("stuck at 0") != std::string::npos);
        model.breakTdo(-1);
        CHECK(chain.detect(det, err) && det.size() == 1);
    }

    printf("ALL OK\n");
    return 0;
}
