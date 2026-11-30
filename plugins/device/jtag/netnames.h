#pragma once
// The names of the nets of a board, read from the constraint files of the FPGA tools: which signal of the design is
// on which ball. Qt free (tested by tools/jtagcore_test.cpp).
//
//   Xilinx XDC    set_property PACKAGE_PIN T22 [get_ports {led[0]}]
//                 set_property -dict {PACKAGE_PIN T22 IOSTANDARD LVCMOS33} [get_ports led0]
//   Intel QSF     set_location_assignment PIN_AF14 -to CLOCK_50
//   Lattice LPF   LOCATE COMP "led_0" SITE "A5";
//
// The result maps the ball (upper case) to the name. Everything that is not a pin assignment is skipped.
#include <cctype>
#include <cstdint>
#include <map>
#include <regex>
#include <string>
#include <vector>

namespace jtag {

enum class NetFormat { Unknown, Xdc, Qsf, Lpf };

namespace netdetail {

inline std::string upper(std::string s)
{
    for (char &c : s)
        c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

inline std::string lower(std::string s)
{
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline std::string trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

inline std::string unquote(std::string s)
{
    s = trim(s);
    while (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '{' && s.back() == '}')))
        s = trim(s.substr(1, s.size() - 2));
    return s;
}

// The lines of a file; a line that ends with a backslash continues on the next one. A comment (# at the start of a
// word) is cut off.
inline std::vector<std::string> logicalLines(const std::string &text)
{
    std::vector<std::string> out;
    std::string current;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '#' && (i == 0 || std::isspace(static_cast<unsigned char>(line[i - 1])) || line[i - 1] == ';')) {
                line.resize(i);
                break;
            }
        }
        const std::string t = trim(line);
        if (!t.empty() && t.back() == '\\') {
            current += t.substr(0, t.size() - 1) + " ";
            continue;
        }
        current += line;
        if (!trim(current).empty())
            out.push_back(current);
        current.clear();
    }
    if (!trim(current).empty())
        out.push_back(current);
    return out;
}

} // namespace netdetail

// By the extension of the file name; Unknown for anything else.
inline NetFormat netFormatOf(const std::string &fileName)
{
    const size_t dot = fileName.rfind('.');
    if (dot == std::string::npos)
        return NetFormat::Unknown;
    const std::string ext = netdetail::lower(fileName.substr(dot + 1));
    if (ext == "xdc")
        return NetFormat::Xdc;
    if (ext == "qsf")
        return NetFormat::Qsf;
    if (ext == "lpf")
        return NetFormat::Lpf;
    return NetFormat::Unknown;
}

// Which kind of file describes the devices of a maker (JEDEC code): the names of a board are given in the files of
// the tool of the device.
inline NetFormat netFormatOfMaker(uint32_t manufacturer)
{
    switch (manufacturer) {
    case 0x049: return NetFormat::Xdc;   // Xilinx
    case 0x06E: return NetFormat::Qsf;   // Intel (Altera)
    case 0x021: return NetFormat::Lpf;   // Lattice
    default: return NetFormat::Unknown;
    }
}

inline std::map<std::string, std::string> parseNets(const std::string &text, NetFormat format)
{
    using namespace netdetail;
    std::map<std::string, std::string> nets;
    auto put = [&](const std::string &ball, const std::string &name) {
        const std::string b = upper(trim(ball));
        const std::string n = trim(name);
        if (!b.empty() && !n.empty())
            nets.emplace(b, n);   // the first assignment of a ball stays
    };
    static const std::regex xdcPin(R"re((?:PACKAGE_PIN|LOC)\s+\{?\s*([A-Za-z0-9_]+))re", std::regex::icase);
    static const std::regex xdcPort(R"re(get_ports\s+(?:-[A-Za-z_]+\s+)*(?:\{\s*([^}]*?)\s*\}|"([^"]*)"|([^\s\]\}]+)))re", std::regex::icase);
    static const std::regex qsf(R"re(set_location_assignment\s+(?:"([^"]+)"|(\S+))\s+-to\s+(?:"([^"]+)"|(\S+)))re", std::regex::icase);
    static const std::regex lpf(R"re(LOCATE\s+COMP\s+(?:"([^"]+)"|(\S+))\s+SITE\s+(?:"([^"]+)"|([^\s;]+)))re", std::regex::icase);

    for (const std::string &line : logicalLines(text)) {
        std::smatch m;
        switch (format) {
        case NetFormat::Xdc: {
            std::smatch p, n;
            if (std::regex_search(line, p, xdcPin) && std::regex_search(line, n, xdcPort)) {
                std::string name = n[1].matched ? n[1].str() : (n[2].matched ? n[2].str() : n[3].str());
                // a list of ports in braces: the first one
                const size_t space = name.find_first_of(" \t");
                if (space != std::string::npos)
                    name = name.substr(0, space);
                put(p[1].str(), name);
            }
            break;
        }
        case NetFormat::Qsf:
            if (std::regex_search(line, m, qsf)) {
                std::string pin = m[1].matched ? m[1].str() : m[2].str();
                if (upper(pin).rfind("PIN_", 0) == 0)
                    pin = pin.substr(4);
                put(pin, unquote(m[3].matched ? m[3].str() : m[4].str()));
            }
            break;
        case NetFormat::Lpf:
            if (std::regex_search(line, m, lpf))
                put(m[3].matched ? m[3].str() : m[4].str(), m[1].matched ? m[1].str() : m[2].str());
            break;
        case NetFormat::Unknown:
            break;
        }
    }
    return nets;
}

} // namespace jtag
