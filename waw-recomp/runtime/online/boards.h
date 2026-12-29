#pragma once
// World at War's leaderboards, kept by the players themselves: there is no
// Xbox LIVE to keep them. Every copy holds its own player's scores and the last
// ones it was given of the others it met, and copies that hear each other hand
// theirs over (players.cpp carries the packets).
//
// A copy speaks for its own player alone: what arrives is kept under the player
// its sender is known as, and never under this one. What a score is worth is
// still its owner's word, as everything between friends' copies is.
//
// Nothing here knows the title's memory: waw_boards.h does.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace online::boards
{
    // A board's numbers by the title's property ids. An id's top digit is what
    // it is: 1 a 32-bit number, 2 a 64-bit one.
    using Numbers = std::map<uint32_t, int64_t>;

    // The number a board is ordered by, 0 for a board that is none of the title's.
    uint32_t RatingOf(uint32_t board);
    // The number behind a board's column, 0 for none.
    uint32_t ColumnOf(uint32_t board, uint32_t column);

    struct Row
    {
        uint64_t account = 0;
        std::string name;
        uint32_t rank = 0;      // 1 is the best; equal ratings have ranks of their own
        int64_t rating = 0;
        Numbers numbers;
    };

    // This player's own row of a board, in place of the one before. False for a
    // board or numbers that are not the title's. Keep() then saves them.
    bool Write(uint32_t board, const Numbers& numbers);
    void Keep(uint64_t account, const std::string& name);
    // A board's rows, best first.
    std::vector<Row> Read(uint32_t board);

    struct Known
    {
        uint64_t account = 0;
        std::string name;
    };
    // The others whose scores are here, by name.
    std::vector<Known> Others(uint64_t account);

    // The player has another number from now on (kernel::MovePlayerData).
    void Move(uint64_t from, uint64_t to);

    // Between copies. `magic` and `instance` begin every packet, as players.cpp
    // sorts them by.
    struct Envelope
    {
        uint32_t magic = 0;      // as it travels
        uint32_t instance = 0;
    };
    // What this copy says to everyone every few seconds; empty when it is not
    // time. A player without scores says that he has none.
    std::vector<uint8_t> Offer(const Envelope& envelope, uint64_t account);
    // A packet of the player `account`, whose name is `name`, at `from`.
    void Heard(const Envelope& envelope, uint64_t own, uint64_t from, uint64_t account, const std::string& name,
               const uint8_t* bytes, size_t size, const std::function<void(const std::vector<uint8_t>&)>& answer);

    void ForgetForTest();
}
