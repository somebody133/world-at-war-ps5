#pragma once
// Random bytes that nobody can work out, and the password a player gives his
// friends (MW2_HOST_PASSWORD).
#ifdef MW2_PS5
#include <cstddef>
#include <string>

namespace ps5
{
    // From the kernel's generator. The SDK's arc4random starts from the
    // processor's clock alone, so it is only stirred in.
    void Random(void* bytes, size_t size);

    // Ten characters, with a number, a small letter, a capital and a symbol
    // among them, all of which the on-screen keyboard has and none of which is
    // taken for another when read out.
    std::string NewPassword();
    // Whether it is one that builds before v13 made: eight small letters and
    // numbers. What a player typed himself is his own, and is left.
    bool OldPassword(const std::string& text);
}
#endif
