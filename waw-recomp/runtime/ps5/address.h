#pragma once
// The address friends type to join a game this console hosts
// (online/host_relay.h): the home's on the internet, which only somebody
// outside can tell, and the console's own on the home network. Asked with STUN
// (RFC 8489), one small question to a public server, and only when the player
// wants to see it.
#ifdef MW2_PS5
#include <cstddef>
#include <cstdint>
#include <string>

namespace ps5::address
{
    // Starts looking, on a thread of its own; nothing while a look is on.
    void Look();
    struct Seen
    {
        bool looking = false;
        std::string internet, home;     // empty: not known
    };
    Seen Now();

    // The address in a server's answer to the question with this id (12 bytes),
    // in network order; 0 when it is no such answer.
    uint32_t InAnswer(const uint8_t* bytes, size_t size, const uint8_t* id);
}
#endif  // MW2_PS5
