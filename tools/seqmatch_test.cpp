// Standalone test of the sequence marks of the console's Hex view (no Qt). Run from the repo root:
//   g++ -std=c++17 -Wall -Wextra -Iplugins/device/console tools/seqmatch_test.cpp -o /tmp/seqmatch_test && /tmp/seqmatch_test
#include "seqmatch.h"
#include <cstdio>
using namespace seqmatch;
#define CHECK(c) do{ if(!(c)){ printf("FAIL line %d: %s\n",__LINE__,#c); return 1;} }while(0)

static std::vector<int> t(const std::vector<uint8_t> &d, size_t pos, size_t n, const std::vector<Pattern> &p)
{
    return tags(d.data(), d.size(), pos, n, p);
}

int main()
{
    const std::vector<uint8_t> d = {0x00, 0xAA, 0x55, 0x01, 0xAA, 0x55, 0x7E, 0x01, 0xAA};
    const std::vector<Pattern> p = {{0xAA, 0x55}, {0x7E, 0x01}};

    // whole data in one go
    auto all = t(d, 0, d.size(), p);
    CHECK((all == std::vector<int>{-1, 0, 0, -1, 0, 0, 1, 1, -1}));

    // a row in the middle: the match that starts in the previous row still colours its tail
    auto row = t(d, 2, 3, p);                 // bytes 55 01 AA
    CHECK((row == std::vector<int>{0, -1, 0}));   // 55 closes AA 55 (started at 1); AA at 4 opens AA 55

    // the data ends inside a possible match: no mark until the rest arrives
    auto cut = t(d, 8, 1, p);
    CHECK((cut == std::vector<int>{-1}));
    std::vector<uint8_t> more = d;
    more.push_back(0x55);
    CHECK((t(more, 8, 2, p) == std::vector<int>{0, 0}));

    // earlier pattern wins on overlap
    const std::vector<Pattern> q = {{0xAA, 0x55, 0x01}, {0x55, 0x01}};
    CHECK((t(d, 0, 4, q) == std::vector<int>{-1, 0, 0, 0}));

    // no patterns, empty pattern, row past the end
    CHECK((t(d, 0, 3, {}) == std::vector<int>{-1, -1, -1}));
    CHECK((t(d, 0, 3, {Pattern{}}) == std::vector<int>{-1, -1, -1}));
    CHECK((t(d, 20, 2, p) == std::vector<int>{-1, -1}));
    // a row longer than the data
    CHECK((t(d, 7, 5, p).size() == 5));

    printf("ALL OK\n");
    return 0;
}
