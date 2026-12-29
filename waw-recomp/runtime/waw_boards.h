#pragma once
// World at War's multiplayer leaderboards as the title asks Xbox LIVE for them:
// the console's structures in its memory on one side, the players' own store
// (online/boards.h) on the other.
#if defined(WAW_TITLE_MP)
#include <cstdint>
#include <string>
#include <vector>

namespace waw::boards
{
    // XSessionWriteStats: this player's totals after a match. Another player's
    // are not this copy's to say.
    void Write(uint32_t message, uint64_t account, const std::string& name);

    // XUserReadStats: the boards' rows of the players named. False when the
    // request makes no sense.
    bool ReadPlayers(uint32_t message);

    // A list of a board by rank or around a player, as XamUserCreateStatsEnumerator
    // starts it and one XamEnumerate reads it whole.
    struct List
    {
        struct Wanted
        {
            uint32_t board = 0;
            std::vector<uint16_t> columns;
        };
        std::vector<Wanted> wanted;
        bool byPlayer = false;
        uint64_t pivot = 0;      // the player, or the first rank
        uint32_t rows = 0;
    };
    // The buffer it takes; 0 when the request makes no sense.
    uint32_t Begin(List& list, uint32_t type, uint64_t pivot, uint32_t rows, uint32_t count, uint32_t specifications);
    bool Read(const List& list, uint32_t buffer, uint32_t size);

    // XFriendsCreateEnumerator's friends: the others whose scores are here.
    constexpr uint32_t kFriendSize = 0xC4;
    uint32_t ReadFriends(uint32_t buffer, uint32_t size, uint32_t most, size_t& next, uint64_t own);
}
#endif
