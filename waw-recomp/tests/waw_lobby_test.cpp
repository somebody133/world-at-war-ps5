// World at War's lobby (runtime/waw_lobby.h): with bots it starts without two
// sides of players, and the title's own rules are back without them.
#include "runtime/bots.h"
#include "runtime/guest_memory.h"
#include "runtime/title.h"
#include "runtime/waw_lobby.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>


static int g_bots = 7;
int bots::Count() { return g_bots; }
bool bots::ConsoleLine(const char* text) { return std::sscanf(text, "bots %d", &g_bots) == 1; }

static uint8_t* g_memory = nullptr;
uint8_t* guest::Base() { return g_memory; }

static void Put(uint32_t at, uint32_t value) { value = __builtin_bswap32(value); std::memcpy(g_memory + at, &value, 4); }
static uint32_t Get(uint32_t at) { uint32_t value; std::memcpy(&value, g_memory + at, 4); return __builtin_bswap32(value); }

int main()
{
    g_memory = static_cast<uint8_t*>(mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_memory != MAP_FAILED);
    constexpr uint32_t kTeams = 0x86001000, kLeast = 0x86002000;
    const auto teams = [&] { return g_memory[kTeams + T_DVAR_CURRENT]; };
    const auto least = [&] { return Get(kLeast + T_DVAR_CURRENT); };

    waw::LobbyFrame(1);                    // nothing is registered yet
    Put(T_DATA_PartyAutoTeamsDvar, kTeams);
    Put(T_DATA_PartyMinPlayersDvar, kLeast);
    g_memory[kTeams + T_DVAR_CURRENT] = 1;
    Put(kLeast + T_DVAR_CURRENT, 2);

    waw::LobbyFrame(1);                    // alone
    assert(!teams() && least() == 1);
    waw::LobbyFrame(2);                    // a friend is there: he is waited for
    assert(!teams() && least() == 2);
    waw::LobbyFrame(1);
    assert(least() == 1);
    Put(kLeast + T_DVAR_CURRENT, 3);       // the title sets it again
    waw::LobbyFrame(1);
    assert(least() == 1);
    g_bots = 0;
    waw::LobbyFrame(1);
    assert(teams() == 1 && least() == 3);
    g_memory[kTeams + T_DVAR_CURRENT] = 0; // the title's own choice stands
    waw::LobbyFrame(2);
    assert(!teams() && least() == 3 && Get(T_DATA_PlayersOnline) == 2);

    // Bots, at once between matches and never during one.
    using waw::Match;
    waw::WantBots(7);
    assert(g_bots == 7 && waw::MatchNow() == Match::None);
    waw::MatchIs(Match::Hosts, true);
    waw::WantBots(0);
    waw::MatchIs(Match::Hosts, false);     // another session of the title's
    assert(g_bots == 7 && waw::MatchNow() == Match::Hosts);
    waw::MatchIs(Match::None, false);
    assert(g_bots == 0);
    waw::MatchIs(Match::Visits, true);
    waw::WantBots(7); waw::WantBots(0); waw::WantBots(7);
    assert(g_bots == 0 && waw::MatchNow() == Match::Visits);
    waw::MatchIs(Match::Hosts, true);      // the next, with no word of the last one's end
    assert(g_bots == 7);
    g_bots = 3;                            // told once
    waw::MatchIs(Match::None, false);
    assert(g_bots == 3);
}
