#pragma once
#include <cstdint>
#include <string_view>

// World at War's sounds that go to the PlayStation 5's controller
// (waw_pad_sounds.cpp, ps5/pad_sounds.h).
namespace waw
{
#if defined(MW2_PS5) && defined(WAW_TITLE_MP)
    // The alias a headshot's sound was looked up as, just now.
    void HeadshotIs(uint32_t alias);
    // The server's command the client is about to carry out: some tell who
    // called a kill streak in.
    void ServerSays(const uint8_t* base);
    // Who `text`, as the server sends it, says called one in, and which line
    // of the announcer's tells of the same one. Null where it says no such thing.
    const char* CalledIn(std::string_view text, std::string_view& caller);
    // Whether that is the player of this name, with a clan tag or without.
    bool IsNamed(std::string_view caller, std::string_view name);
#else
    inline void HeadshotIs(uint32_t) {}
    inline void ServerSays(const uint8_t*) {}
#endif
}
