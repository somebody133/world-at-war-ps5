#pragma once
// Voice chat's way to the other players: over the online service, beside the
// title's own datagrams, on a port the title does not have. The relay hands it
// on as it does those, and copies that know nothing of it never read it.
//
// Who hears whom: everyone in the same session, of either team. A session's
// tag is made from its id with its key (kernel::VoiceRooms), so it means
// something only to who is in it. A copy with voice chat on says its tags to
// everyone the service reaches, once a second, and speech goes only to the
// copies that said one of the same, one by one.
//
// Speech is not encrypted: a relay's owner could listen, as on the console's
// own system link nobody was kept from it.
#include "engine.h"
#include "../online/service.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <vector>

namespace voice
{
    class Link
    {
    public:
        using Clock = std::chrono::steady_clock;

        // What came since the last time goes to `listener`, and what this copy
        // has to say of itself goes out. A few times in 20 ms is enough. No
        // rooms, or `on` false: nobody is told anything, and nobody is heard.
        void Step(online::Service& service, Listener& listener, const std::vector<uint64_t>& rooms, bool on, Clock::time_point now);
        // A packet of the Talker's, to everyone in the room.
        void Say(online::Service& service, const std::vector<uint8_t>& packet);
        // How many can hear this player.
        size_t Others() const { return others_.size(); }
        // The frames a packet should carry, so that a full match stays well
        // inside what a relay hands on for one copy (1000 packets a second).
        uint32_t Bundle() const { return others_.size() <= 8 ? 1 : others_.size() <= 12 ? 2 : 3; }
        uint64_t Sent() const { return sent_; }

    private:
        void Announce(online::Service& service, Clock::time_point now);

        std::vector<uint64_t> rooms_;
        std::map<uint64_t, Clock::time_point> others_;
        Clock::time_point said_{};
        uint64_t sent_ = 0;
    };
}
