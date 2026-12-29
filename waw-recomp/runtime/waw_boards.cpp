// World at War's leaderboards in the console's structures (waw_boards.h).
#include "waw_boards.h"

#if defined(WAW_TITLE_MP)
#include "guest.h"
#include "log.h"
#include "online/boards.h"
#include "waw_lobby.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <set>

namespace
{
    // XUSER_STATS_READ_RESULTS { views, view* }
    // XUSER_STATS_VIEW { board, rows in all, rows given, row* }
    // XUSER_STATS_ROW { xuid, rank, pad, rating, name[16], columns, column* }
    // XUSER_STATS_COLUMN { id, pad, XUSER_DATA { type, pad, value } }
    // XUSER_STATS_SPEC { board, columns, id[64] }
    constexpr uint32_t kResults = 8, kView = 16, kRow = 48, kColumn = 24, kSpec = 136, kMostColumns = 64;
    constexpr uint32_t kMostViews = 64, kMostRows = 100, kMostPlayers = 101;
    constexpr uint64_t kAccount = 0xFFFFFFFFFFFFull, kLive = 0x0009000000000000ull;
    constexpr uint32_t kFriendOnline = 1;

    using online::boards::Row;
    using Wanted = waw::boards::List::Wanted;

    bool Specifications(uint32_t at, uint32_t count, std::vector<Wanted>& out)
    {
        if (!at || !count || count > kMostViews) return false;
        for (uint32_t i = 0; i < count; i++)
        {
            const auto* spec = GuestPtr<be32>(at + i * kSpec);
            const uint32_t columns = spec[1];
            if (columns > kMostColumns) return false;
            Wanted wanted{ spec[0], {} };
            const auto* ids = GuestPtr<be16>(at + i * kSpec + 8);
            for (uint32_t c = 0; c < columns; c++) wanted.columns.push_back(ids[c]);
            out.push_back(std::move(wanted));
        }
        return true;
    }

    struct Chosen
    {
        std::vector<Row> rows;
        size_t total = 0;      // on the board, these among them
    };

    // Everything, one after another: the header, the views, then each view's
    // rows and their columns. A row that does not fit is left out.
    bool Lay(uint32_t buffer, uint32_t size, const std::vector<Wanted>& wanted, const std::vector<Chosen>& chosen)
    {
        const uint32_t views = uint32_t(wanted.size());
        if (!buffer || size < kResults + views * kView) return false;
        auto* header = GuestPtr<be32>(buffer);
        header[0] = views;
        header[1] = buffer + kResults;
        uint32_t at = kResults + views * kView;
        for (uint32_t i = 0; i < views; i++)
        {
            const uint32_t each = kRow + uint32_t(wanted[i].columns.size()) * kColumn;
            const uint32_t rows = std::min<uint32_t>(uint32_t(chosen[i].rows.size()), (size - at) / each);
            auto* view = GuestPtr<be32>(buffer + kResults + i * kView);
            view[0] = wanted[i].board;
            view[1] = uint32_t(chosen[i].total);
            view[2] = rows;
            view[3] = rows ? buffer + at : 0;
            uint32_t columnsAt = at + rows * kRow;
            for (uint32_t r = 0; r < rows; r++, at += kRow)
            {
                const Row& row = chosen[i].rows[r];
                auto* out = GuestPtr<uint8_t>(buffer + at);
                std::memset(out, 0, kRow);
                *reinterpret_cast<be64*>(out) = kLive | (row.account & kAccount);
                *reinterpret_cast<be32*>(out + 8) = row.rank;
                *reinterpret_cast<be64*>(out + 16) = uint64_t(row.rating);
                std::snprintf(reinterpret_cast<char*>(out + 24), 16, "%s", row.name.c_str());
                *reinterpret_cast<be32*>(out + 40) = uint32_t(wanted[i].columns.size());
                *reinterpret_cast<be32*>(out + 44) = buffer + columnsAt;
                for (const uint16_t column : wanted[i].columns)
                {
                    auto* cell = GuestPtr<uint8_t>(buffer + columnsAt);
                    std::memset(cell, 0, kColumn);
                    *reinterpret_cast<be16*>(cell) = column;
                    const uint32_t id = online::boards::ColumnOf(wanted[i].board, column);
                    const auto value = row.numbers.find(id);
                    const int64_t number = value == row.numbers.end() ? 0 : value->second;
                    const bool wide = id >> 28 == 2;
                    cell[8] = wide ? 2 : 1;
                    if (wide) *reinterpret_cast<be64*>(cell + 16) = uint64_t(number);
                    else *reinterpret_cast<be32*>(cell + 16) = uint32_t(number);
                    columnsAt += kColumn;
                }
            }
            at = columnsAt;
        }
        return true;
    }
}

void waw::boards::Write(uint32_t message, uint64_t account, const std::string& name)
{
    // { session, pad, xuid, views, view* }, a view { board, numbers, number* },
    // a number { id, pad, type, pad, value }
    const auto* words = GuestPtr<be32>(message);
    if (!words) return;
    const uint64_t player = *reinterpret_cast<const be64*>(words + 2) & kAccount;
    const uint32_t views = words[4], viewsAt = words[5];
    if (player != (account & kAccount) || !viewsAt || views > kMostViews) return;
    for (uint32_t i = 0; i < views; i++)
    {
        const auto* view = GuestPtr<be32>(viewsAt + i * 12);
        const uint32_t board = view[0], count = view[1], at = view[2];
        if (!at || count > kMostColumns) continue;
        online::boards::Numbers numbers;
        bool any = false;
        for (uint32_t n = 0; n < count; n++)
        {
            const auto* number = GuestPtr<uint8_t>(at + n * kColumn);
            const uint32_t id = *reinterpret_cast<const be32*>(number);
            int64_t value;
            if (id >> 28 == 2) value = int64_t(uint64_t(*reinterpret_cast<const be64*>(number + 16)));
            else if (id >> 28 == 1) value = int32_t(uint32_t(*reinterpret_cast<const be32*>(number + 16)));
            else continue;
            numbers[id] = value;
            any |= value != 0;
        }
        // The title says nothing but zeros when it has not read the player's
        // totals: that is not what he has.
        if (any) online::boards::Write(board, numbers);
    }
    online::boards::Keep(account, name);
}

bool waw::boards::ReadPlayers(uint32_t message)
{
    // { title, players, player*, specs, spec*, size, results* }
    const auto* read = GuestPtr<be32>(message);
    std::vector<Wanted> wanted;
    if (!read || !Specifications(read[4], read[3], wanted)) return false;
    const uint32_t players = read[1], playersAt = read[2];
    if (players > kMostPlayers || (players && !playersAt)) return false;
    std::set<uint64_t> asked;
    for (uint32_t i = 0; i < players; i++) asked.insert(uint64_t(*GuestPtr<be64>(playersAt + i * 8)) & kAccount);
    std::vector<Chosen> chosen;
    for (const Wanted& one : wanted)
    {
        Chosen some;
        some.rows = online::boards::Read(one.board);
        some.total = some.rows.size();
        std::erase_if(some.rows, [&](const Row& row) { return !asked.count(row.account & kAccount); });
        chosen.push_back(std::move(some));
    }
    return Lay(read[6], read[5], wanted, chosen);
}

uint32_t waw::boards::Begin(List& list, uint32_t type, uint64_t pivot, uint32_t rows, uint32_t count, uint32_t specifications)
{
    constexpr uint32_t kByPlayer = 0, kByRank = 1;
    if ((type != kByPlayer && type != kByRank) || !rows || rows > kMostRows) return 0;
    if (!Specifications(specifications, count, list.wanted)) return 0;
    list.byPlayer = type == kByPlayer;
    list.pivot = pivot;
    list.rows = rows;
    uint32_t size = kResults;
    for (const Wanted& one : list.wanted) size += kView + rows * (kRow + uint32_t(one.columns.size()) * kColumn);
    return size;
}

bool waw::boards::Read(const List& list, uint32_t buffer, uint32_t size)
{
    std::vector<Chosen> chosen;
    for (const Wanted& one : list.wanted)
    {
        Chosen some;
        std::vector<Row> all = online::boards::Read(one.board);
        some.total = all.size();
        size_t first = 0;
        if (list.byPlayer)
        {
            // Around the player, the page full where the board is long enough.
            // Someone who is not on it gets nothing, and the title asks by rank.
            const auto at = std::find_if(all.begin(), all.end(), [&](const Row& row) { return (row.account & kAccount) == (list.pivot & kAccount); });
            first = at == all.end() ? all.size() : size_t(at - all.begin());
            if (at != all.end())
            {
                first -= std::min<size_t>(first, list.rows / 2);
                first = std::min(first, all.size() - std::min<size_t>(all.size(), list.rows));
            }
        }
        else first = size_t(std::min<uint64_t>(all.size(), list.pivot ? list.pivot - 1 : 0));
        const size_t last = std::min(all.size(), first + list.rows);
        some.rows.assign(all.begin() + ptrdiff_t(first), all.begin() + ptrdiff_t(last));
        chosen.push_back(std::move(some));
    }
    return Lay(buffer, size, list.wanted, chosen);
}

uint32_t waw::boards::ReadFriends(uint32_t buffer, uint32_t size, uint32_t most, size_t& next, uint64_t own)
{
    // XONLINE_FRIEND { xuid, name[16], state, ... }
    if (!buffer) return 0;
    const std::vector<online::boards::Known> others = online::boards::Others(own & kAccount);
    uint32_t given = 0;
    for (; next < others.size() && given < most && (given + 1) * kFriendSize <= size; next++, given++)
    {
        auto* out = GuestPtr<uint8_t>(buffer + given * kFriendSize);
        std::memset(out, 0, kFriendSize);
        *reinterpret_cast<be64*>(out) = kLive | (others[next].account & kAccount);
        std::snprintf(reinterpret_cast<char*>(out + 8), 16, "%s", others[next].name.c_str());
        *reinterpret_cast<be32*>(out + 24) = kFriendOnline;
    }
    return given;
}
#endif
