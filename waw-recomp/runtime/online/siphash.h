#pragma once
// SipHash-2-4 of one 64-bit word: a number nobody without the key can make,
// nor work the key out of.
#include <array>
#include <cstdint>

namespace online
{
    inline uint64_t Sip(const std::array<uint64_t, 2>& key, uint64_t word)
    {
        uint64_t a = key[0] ^ 0x736f6d6570736575ull, b = key[1] ^ 0x646f72616e646f6dull,
                 c = key[0] ^ 0x6c7967656e657261ull, d = key[1] ^ 0x7465646279746573ull;
        const auto turn = [](uint64_t v, int by) { return v << by | v >> (64 - by); };
        const auto rounds = [&](int count) {
            while (count--)
            {
                a += b; b = turn(b, 13); b ^= a; a = turn(a, 32);
                c += d; d = turn(d, 16); d ^= c;
                a += d; d = turn(d, 21); d ^= a;
                c += b; b = turn(b, 17); b ^= c; c = turn(c, 32);
            }
        };
        for (const uint64_t m : { word, uint64_t(8) << 56 }) { d ^= m; rounds(2); a ^= m; }
        c ^= 0xff;
        rounds(4);
        return a ^ b ^ c ^ d;
    }
}
