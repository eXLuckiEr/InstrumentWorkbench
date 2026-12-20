#pragma once
// Finding the user's byte sequences (frame headers) in a dump. No Qt, so it is tested on its own
// (tools/seqmatch_test.cpp).
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace seqmatch {

using Pattern = std::vector<uint8_t>;

inline size_t maxLength(const std::vector<Pattern> &patterns)
{
    size_t n = 0;
    for (const Pattern &p : patterns)
        n = p.size() > n ? p.size() : n;
    return n;
}

// For each byte of data[pos, pos+count): the index of the first pattern that covers it, or -1.
// A match may start before `pos` (a sequence cut by the end of the previous row) and may be only as long as
// the data is. Empty patterns are ignored.
inline std::vector<int> tags(const uint8_t *data, size_t size, size_t pos, size_t count,
                             const std::vector<Pattern> &patterns)
{
    std::vector<int> out(count, -1);
    if (pos >= size)
        return out;
    const size_t end = (pos + count < size) ? pos + count : size;     // one past the last byte to tag
    const size_t maxLen = maxLength(patterns);
    if (maxLen == 0)
        return out;
    const size_t from = pos + 1 >= maxLen ? pos + 1 - maxLen : 0;
    for (size_t start = from; start < end; ++start) {
        for (size_t i = 0; i < patterns.size(); ++i) {
            const Pattern &p = patterns[i];
            if (p.empty() || start + p.size() > size || std::memcmp(data + start, p.data(), p.size()) != 0)
                continue;
            for (size_t k = start; k < start + p.size(); ++k) {
                if (k >= pos && k < end && out[k - pos] < 0)
                    out[k - pos] = int(i);
            }
        }
    }
    return out;
}

} // namespace seqmatch
