#pragma once
// What the relay server last said to this copy, for a screen that tells the
// player what to correct (the PlayStation 5's debug menu, WhyNotLive).
#include <atomic>

namespace online
{
    enum class ServerSaid { Nothing, Joined, WrongPassword, Refused, NoAnswer };
    inline std::atomic<ServerSaid>& LastAnswer()
    {
        static std::atomic<ServerSaid> said{ ServerSaid::Nothing };
        return said;
    }
}
