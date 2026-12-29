// World at War's multiplayer lobby (waw_lobby.h).
#include "waw_lobby.h"
#include "title.h"

#if defined(WAW_TITLE_MP)
#include "bots.h"
#include "guest_memory.h"
#include "log.h"

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace
{
    uint32_t Load(uint32_t address)
    {
        uint32_t value;
        std::memcpy(&value, guest::Base() + address, sizeof value);
        return __builtin_bswap32(value);
    }
    void Store(uint32_t address, uint32_t value)
    {
        value = __builtin_bswap32(value);
        std::memcpy(guest::Base() + address, &value, sizeof value);
    }

    // Where a dvar's value is, 0 before the title has registered it.
    uint32_t ValueOf(uint32_t pointer)
    {
        const uint32_t dvar = Load(pointer);
        return dvar >= 0x82000000u && dvar < 0x90000000u && !(dvar & 3) ? dvar + T_DVAR_CURRENT : 0;
    }

    // A lobby makes its two sides before the match, a party always on one: a
    // player alone, or friends who came by an invitation, wait there for others
    // for good. With bots, who come once the match runs, the lobby is not to
    // make sides. The match's own script then puts each player, and each bot,
    // on the smaller side. One player is enough while nobody else is online:
    // a friend who is there is waited for.
    void PartyFrame(size_t online)
    {
        static uint32_t s_players = 0;         // the title's own, while this one's stands
        static bool s_teams = false;
        const uint32_t automatic = ValueOf(T_DATA_PartyAutoTeamsDvar), least = ValueOf(T_DATA_PartyMinPlayersDvar);
        if (!automatic || !least) return;
        uint8_t& makes = guest::Base()[automatic];
        const bool bots = bots::Count() > 0;
        if (bots && makes) { makes = 0; s_teams = true; }
        else if (!bots && s_teams) { makes = 1; s_teams = false; }
        if (const uint32_t now = Load(least); bots && online < 2)
        {
            if (now > 1) { s_players = now; Store(least, 1); }
        }
        else if (s_players) { Store(least, s_players); s_players = 0; }
    }
}

namespace
{
    std::mutex g_matchLock;
    std::atomic<waw::Match> g_match{ waw::Match::None };
    int g_botsNext = -1;        // for the next match, -1 for as it is

    void SetBots(int count) { bots::ConsoleLine(("bots " + std::to_string(count)).c_str()); }
}

void waw::MatchIs(Match match, bool starts)
{
    std::lock_guard guard(g_matchLock);
    if (const Match was = g_match.exchange(match); was != match)
        LOGI("match: %s", match == Match::Hosts ? "this copy hosts it" : match == Match::Visits ? "another player hosts it" : "over, or left");
    if ((match != Match::None && !starts) || g_botsNext < 0) return;
    SetBots(g_botsNext);
    g_botsNext = -1;
}

waw::Match waw::MatchNow() { return g_match; }

void waw::WantBots(int count)
{
    std::lock_guard guard(g_matchLock);
    if (g_match == Match::None) SetBots(count);
    else
    {
        g_botsNext = count;
        LOGI("match: %d bots from the next one", count);
    }
}

void waw::LobbyFrame(size_t online)
{
    // Live hid who else was in a public lobby until there were four. The copy
    // that hosts the lobby decides it for everyone in it.
    if (const uint32_t at = ValueOf(T_DATA_MatchedPlayerCountDvar))
        if (const uint32_t count = Load(at); count && count <= 24)
        {
            Store(at, 0);
            LOGI("lobby: players go by their names, and not from %u of them on", count);
        }
    PartyFrame(online);
    if (Load(T_DATA_PlayersOnline) != uint32_t(online)) Store(T_DATA_PlayersOnline, uint32_t(online));
}
#endif
