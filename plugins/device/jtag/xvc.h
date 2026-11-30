#pragma once
// Xilinx Virtual Cable (XVC) 1.0 as a JTAG cable, without Qt: the packing of the requests. Moving the bytes
// (a TCP socket) is an IXvcLink. XVC is a TCP protocol that Vivado's hw_server, many Linux boards and small
// programs for FTDI cables speak:
//   "getinfo:"            -> "xvcServer_v1.0:<max vector length in bytes>\n"
//   "settck:" + u32 ns    -> u32 the period that was set (little endian)
//   "shift:" + u32 bits + TMS vector + TDI vector  ->  TDO vector   (bit 0 of byte 0 goes first)
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "jtagchain.h"

namespace jtag {
namespace xvc {

inline std::vector<uint8_t> pack(const Bits &bits, size_t first, size_t count)
{
    std::vector<uint8_t> out((count + 7) / 8, 0);
    for (size_t i = 0; i < count; ++i)
        if (bits[first + i])
            out[i / 8] = uint8_t(out[i / 8] | (1u << (i % 8)));
    return out;
}

inline void unpack(const uint8_t *bytes, size_t count, Bits &out)
{
    for (size_t i = 0; i < count; ++i)
        out.push_back((bytes[i / 8] >> (i % 8)) & 1);
}

inline void appendText(std::vector<uint8_t> &v, const char *s)
{
    for (; *s; ++s)
        v.push_back(uint8_t(*s));
}

inline void appendU32(std::vector<uint8_t> &v, uint32_t x)
{
    for (int i = 0; i < 4; ++i)
        v.push_back(uint8_t((x >> (8 * i)) & 0xFF));
}

inline std::vector<uint8_t> shiftRequest(const Bits &tms, const Bits &tdi, size_t first, size_t count)
{
    std::vector<uint8_t> r;
    appendText(r, "shift:");
    appendU32(r, uint32_t(count));
    const std::vector<uint8_t> a = pack(tms, first, count), b = pack(tdi, first, count);
    r.insert(r.end(), a.begin(), a.end());
    r.insert(r.end(), b.begin(), b.end());
    return r;
}

inline std::vector<uint8_t> settckRequest(uint32_t periodNs)
{
    std::vector<uint8_t> r;
    appendText(r, "settck:");
    appendU32(r, periodNs);
    return r;
}

// "xvcServer_v1.0:32768" -> 32768. A server that does not tell gets a small safe value.
inline size_t parseMaxVector(const std::string &line)
{
    const size_t colon = line.rfind(':');
    if (colon == std::string::npos)
        return 2048;
    const long n = std::strtol(line.c_str() + colon + 1, nullptr, 10);
    return n >= 8 ? size_t(n) : size_t(2048);
}

} // namespace xvc

class IXvcLink
{
public:
    virtual ~IXvcLink() = default;
    // Sends the request and reads exactly `replyBytes` bytes.
    virtual bool exchange(const std::vector<uint8_t> &request, size_t replyBytes, std::vector<uint8_t> &reply, std::string &err) = 0;
};

class XvcAdapter : public IAdapter
{
public:
    XvcAdapter(IXvcLink &link, size_t maxVectorBytes) : m_link(link), m_maxBits(std::min<size_t>(maxVectorBytes * 8, 65536)) {}

    bool shift(const Bits &tms, const Bits &tdi, Bits &tdo, std::string *error = nullptr) override
    {
        tdo.clear();
        tdo.reserve(tms.size());
        for (size_t first = 0; first < tms.size(); first += m_maxBits) {
            const size_t count = std::min(m_maxBits, tms.size() - first);
            std::vector<uint8_t> reply;
            std::string err;
            if (!m_link.exchange(xvc::shiftRequest(tms, tdi, first, count), (count + 7) / 8, reply, err)
                || reply.size() < (count + 7) / 8) {
                if (error)
                    *error = err.empty() ? std::string("the XVC server did not answer") : err;
                return false;
            }
            xvc::unpack(reply.data(), count, tdo);
        }
        return true;
    }

private:
    IXvcLink &m_link;
    size_t m_maxBits;
};

} // namespace jtag
