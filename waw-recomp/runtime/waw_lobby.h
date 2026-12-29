#pragma once
// World at War's multiplayer lobby, where Live is a relay among friends.
#if defined(WAW_TITLE_MP)
#include <cstddef>

namespace waw
{
    // Once a frame on the title's main thread, with how many copies the
    // service reaches, this one counted: everybody in a Find Match lobby goes
    // by his name, and the players online are the ones there are.
    void LobbyFrame(size_t online);

    // Whose match runs here, told as the title starts and ends its sessions
    // (kernel/xam.cpp). Any thread.
    enum class Match { None, Hosts, Visits };
    void MatchIs(Match match, bool starts);
    Match MatchNow();

    // How many bots the matches this copy hosts are to have. During a match it
    // waits for the end of that one, or the start of the next.
    void WantBots(int count);
}
#endif
