// Which of the title's sounds go to the controller (runtime/waw_pad_sounds.cpp),
// followed from the alias to the data submitted for it.
#include <ppc_recomp_shared.h>
#include "runtime/apu/xma.h"
#include "runtime/ps5/pad_sounds.h"
#include "runtime/title.h"
#include "runtime/waw_pad_sounds.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstring>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>
#include <sys/mman.h>

static uint8_t* g_memory = static_cast<uint8_t*>(mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
static bool g_on = true;
static double g_volume = 0.25;
static uint32_t g_source = 0x5000;
static const std::atomic<float>* g_gain = nullptr;
static uint32_t g_rate = 0, g_data = 0, g_mixes = 0;
using ps5::pad_sounds::At;
static ps5::pad_sounds::Place* g_place = nullptr;

bool ps5::pad_sounds::On() { return g_on; }
void apu::xma::ToController(uint32_t address, uint32_t, const std::atomic<float>* gain, uint32_t rate, ps5::pad_sounds::Place* place)
{
    g_data = address; g_gain = gain; g_rate = rate; g_place = place;
}
void apu::xma::ToMix(uint32_t, uint32_t) { g_mixes++; }

PPC_FUNC(GUEST_FUNC(T_Snd_SetVoice));
PPC_FUNC(GUEST_FUNC(T_Snd_MakeVoice));
PPC_FUNC(GUEST_FUNC(T_Snd_SubmitLoaded));
PPC_FUNC(GUEST_FUNC(T_Snd_SubmitStream));
PPC_FUNC(GUEST_FUNC(T_Snd_Volume));
GUEST_ORIGINAL(T_Snd_SetVoice) {}
GUEST_ORIGINAL(T_Snd_MakeVoice) { ctx.r3.u64 = g_source; }
GUEST_ORIGINAL(T_Snd_SubmitLoaded) {}
GUEST_ORIGINAL(T_Snd_SubmitStream) {}
GUEST_ORIGINAL(T_Snd_Volume) { ctx.f1.f64 = g_volume; }

static void Put(uint32_t at, uint32_t v) { v = __builtin_bswap32(v); std::memcpy(&g_memory[at], &v, 4); }

// Whether `name` on `voice` goes to the controller.
static bool Plays(const char* name, uint32_t voice, bool headshot = false, bool stream = true)
{
    constexpr uint32_t kAlias = 0x100, kRequest = 0x200, kName = 0x300, kPacket = 0x400;
    std::strcpy(reinterpret_cast<char*>(&g_memory[kName]), name);
    Put(kAlias, kName); Put(kRequest, kAlias); Put(kPacket, 0xA0100000u); Put(kPacket + 4, 14336);
    if (headshot) waw::HeadshotIs(kAlias);
    uint8_t* base = g_memory;
    PPCContext ctx{};
    ctx.r3.u64 = voice; ctx.r4.u64 = kRequest;
    GUEST_FUNC(T_Snd_SetVoice)(ctx, base);
    ctx = {}; ctx.r3.u64 = voice; ctx.r5.u64 = 44065; ctx.r6.u64 = 1;
    GUEST_FUNC(T_Snd_MakeVoice)(ctx, base);
    assert(ctx.r3.u32 == g_source);
    ctx = {}; ctx.r3.u64 = T_DATA_SndVoices + voice * T_SND_VOICE_SIZE;
    GUEST_FUNC(T_Snd_Volume)(ctx, base);
    assert(ctx.f1.f64 == g_volume);
    g_data = 0; g_place = nullptr;
    const uint32_t mixes = g_mixes;
    ctx = {}; ctx.r3.u64 = g_source; ctx.r4.u64 = kPacket;
    if (stream) GUEST_FUNC(T_Snd_SubmitStream)(ctx, base);
    else GUEST_FUNC(T_Snd_SubmitLoaded)(ctx, base);
    assert((g_data != 0) == (g_mixes == mixes) || !g_on);
    return g_data == 0xA0100000u && *g_place == At::Controller;
}
static bool Waits() { return g_data && *g_place == At::Waits; }

// The players of a match, the first of them this one's.
constexpr uint32_t kGame = 0x86000000u, kSelf = 5;
static void Players(std::initializer_list<const char*> names)
{
    Put(T_DATA_ClientGamePtr, kGame); Put(kGame, kSelf);
    uint32_t i = kSelf;
    for (uint32_t n = 0; n < T_CG_PLAYER_COUNT; n++) Put(kGame + T_CG_PLAYERS + n * T_CG_PLAYER_SIZE, 0);
    for (const char* name : names)
    {
        const uint32_t at = kGame + T_CG_PLAYERS + i++ * T_CG_PLAYER_SIZE;
        Put(at, 1);
        std::strcpy(reinterpret_cast<char*>(&g_memory[at + T_CG_PLAYER_NAME]), name);
    }
}
// The client's list of commands. `Receives` puts one in it, `Carries` has the
// client carry out the next, which the hook looks at first.
constexpr uint32_t kLink = 0x87000000u, kMatch = 0x88000000u;
static int32_t g_newest = 0, g_fetched = 0;
static void Mode(const char* name) { Put(T_DATA_ClientMatchPtr, kMatch); std::strcpy(reinterpret_cast<char*>(&g_memory[kMatch + T_MATCH_GAME_TYPE]), name); }
static void Receives(const std::string& text)
{
    Put(T_DATA_ClientLinkPtr, kLink);
    Put(kLink + T_LINK_CMD_NEWEST, uint32_t(++g_newest));
    std::strcpy(reinterpret_cast<char*>(&g_memory[kLink + T_LINK_CMDS + uint32_t(g_newest % T_LINK_CMD_COUNT) * T_LINK_CMD_SIZE]), text.c_str());
}
static void Carries()
{
    assert(g_fetched < g_newest);
    Put(kLink + T_LINK_CMD_FETCHED, uint32_t(++g_fetched));
    waw::ServerSays(g_memory);
}
static void Says(const char* command, const std::string& text)
{
    Receives(std::string(command) + " \"" + text + "\"");
    while (g_fetched < g_newest) Carries();
}
static const char* kKeys[] = { "MP_WAR_RADAR_ACQUIRED", "MP_WAR_ARTILLERY_INBOUND", "MP_DOGS_INBOUND" };
static const char* kLines[] = { "ourradaronline", "friendlyartillery", "friendlydogs" };

// A caller, in a process of its own: what was said before counts.
static void Alone(void (*body)())
{
    const pid_t child = fork();
    if (!child) { body(); _exit(0); }
    int status = -1;
    assert(child > 0 && waitpid(child, &status, 0) == child && status == 0);
}
static bool Hears(int kind, uint32_t voice = 104) { return Plays((std::string("US_1mc_") + kLines[kind]).c_str(), voice); }

static void Callers()
{
    std::string_view who;
    assert(waw::CalledIn("MP_WAR_RADAR_ACQUIRED\x15[ab]me^7\x15" "30", who) == std::string("ourradaronline") && who == "[ab]me");
    assert(waw::CalledIn("\x14MP_DOGS_INBOUND\x15^1me^7", who) == std::string("friendlydogs") && who == "^1me");
    assert(!waw::CalledIn("MP_WAR_RADAR_ACQUIRED_ENEMY\x15me^7\x15" "30", who) && !waw::CalledIn("MP_DOGS_INBOUND", who) && !waw::CalledIn("", who) && !waw::CalledIn("\x15me", who));
    assert(waw::IsNamed("me", "me") && waw::IsNamed("[abcd]me", "me") && waw::IsNamed("[x]me", "me"));
    assert(!waw::IsNamed("you", "me") && !waw::IsNamed("some", "me") && !waw::IsNamed("[]me", "me") && !waw::IsNamed("[abcde]me", "me")
        && !waw::IsNamed("[ab]some", "me") && !waw::IsNamed("me2", "me") && !waw::IsNamed("", "") && !waw::IsNamed("Me", "me"));
}
static void Nobody() { Players({ "me", "you" }); for (int k = 0; k < 3; k++) assert(!Hears(k)); }
static void NoMatch() { for (int k = 0; k < 3; k++) { Says("f", std::string(kKeys[k]) + "\x15me^7"); assert(!Hears(k)); } }   // no player table
static void MineAndTheirs()
{
    Players({ "me", "you" });
    for (int k = 0; k < 3; k++)
    {
        Says("f", std::string(kKeys[k]) + "\x15[tag]me^7\x15" "30");
        assert(!Hears((k + 1) % 3));                            // of its own kind only
        assert(Waits());
        assert(Hears(k));
        Says("f", std::string(kKeys[(k + 1) % 3]) + "\x15you^7");
        assert(*g_place == At::Controller);
    }
}
static void Theirs()
{
    Players({ "me", "you" });
    Says("f", "MP_DOGS_INBOUND\x15you^7");
    Says("f", "MP_DOGS_INBOUND\x15me^7");
    assert(!Hears(2) && !g_data);                               // each text for one voice, the oldest first
    assert(Hears(2));
    assert(!Hears(2) && Waits());                               // and no more of them
}
// The voice's command first and its text right behind it, received together:
// known before the voice has any data.
static void Ahead()
{
    Players({ "me", "you" });
    for (const char* who : { "me", "you", "me" })
    {
        Receives("s 1234"); Receives("c 5 \"x\"");
        Receives(std::string("f \"MP_WAR_ARTILLERY_INBOUND\x15") + who + "^7\"");
        Carries();
        const bool mine = !std::strcmp(who, "me");
        assert(Hears(1) == mine && (g_data != 0) == mine);
        Carries(); Carries();
        // Its text counted once, though it was carried out as well.
        assert(!Hears(1) && Waits());
        Receives("f \"MP_WAR_ARTILLERY_INBOUND\x15you^7\""); Carries();
        assert(*g_place == At::Television);
    }
}
// The text comes after the voice has begun: 0, 1, 2 or 50 ms later.
static void Behind()
{
    Players({ "me", "you" });
    for (const int ms : { 0, 1, 2, 50 })
        for (const bool mine : { true, false })
        {
            assert(!Hears(2) && Waits());
            auto* const place = g_place;
            usleep(useconds_t(ms) * 1000);
            Says("f", std::string("MP_DOGS_INBOUND\x15") + (mine ? "me" : "you") + "^7");
            assert(*place == (mine ? At::Controller : At::Television));
        }
    // Two of different kinds at once, the texts the other way round.
    assert(!Hears(0, 104) && Waits());
    auto* const radar = g_place;
    assert(!Hears(1, 105) && Waits());
    auto* const artillery = g_place;
    Says("f", "MP_WAR_ARTILLERY_INBOUND\x15me^7"); Says("f", "MP_WAR_RADAR_ACQUIRED\x15you^7");
    assert(*radar == At::Television && *artillery == At::Controller);
    // Given up on, it stays the television's, and the text is not the next one's.
    assert(!Hears(2) && Waits());
    auto* const late = g_place;
    *late = At::Television;
    Says("f", "MP_DOGS_INBOUND\x15me^7");
    assert(*late == At::Television && !Hears(2) && Waits());
}
// The announcer was still at another line: the text is three seconds old.
static void Before()
{
    Players({ "me", "you" });
    Says("f", "MP_DOGS_INBOUND\x15me^7");
    usleep(3000000);
    assert(Hears(2));
}
static void NoTeams()
{
    Players({ "me", "you" });
    Mode("dm");
    for (int k = 0; k < 3; k++) assert(Hears(k));
    Says("f", "MP_DOGS_INBOUND\x15you^7");
    assert(Hears(2));
    for (const char* mode : { "", "tdm", "dom", "d" }) { Mode(mode); assert(!Hears(1)); }
}
// Another server's numbers begin again, or go on far beyond.
static void AnotherServer()
{
    Players({ "me", "you" });
    for (int i = 0; i < 300; i++) Says("e", "x");
    Says("f", "MP_DOGS_INBOUND\x15me^7");
    g_newest = g_fetched = 0;
    Receives("s 1"); Carries();
    assert(!Hears(2) && Waits());                               // the old one's text is nobody's
    Says("f", "MP_DOGS_INBOUND\x15me^7");
    assert(*g_place == At::Controller);
    g_newest = g_fetched = 5000;
    Says("f", "MP_DOGS_INBOUND\x15me^7");
    assert(Hears(2) && !Hears(2));
}
static void SameName()
{
    Players({ "me", "you", "me" });
    Says("f", "MP_DOGS_INBOUND\x15me^7");
    assert(!Hears(2));
}
static void OtherCommands()
{
    Players({ "me", "you" });
    Says("e", "MP_DOGS_INBOUND\x15me^7"); Says("f", "MP_DOGS_INBOUND_ENEMY\x15me^7"); Says("f", "hello me"); Says("c", "f \"MP_DOGS_INBOUND\x15me^7");
    Receives("f"); Receives("f \""); Receives("f MP_DOGS_INBOUND\x15me^7"); while (g_fetched < g_newest) Carries();
    assert(!Hears(2));
}
// Decided at the voice's first data, not as the voice is set, and once.
static void Order()
{
    Players({ "me", "you" });
    constexpr uint32_t kAlias = 0x100, kRequest = 0x200, kName = 0x300, kPacket = 0x400;
    std::strcpy(reinterpret_cast<char*>(&g_memory[kName]), "US_1mc_friendlydogs");
    Put(kAlias, kName); Put(kRequest, kAlias); Put(kPacket, 0xA0100000u); Put(kPacket + 4, 14336);
    PPCContext ctx{};
    ctx.r3.u64 = 104; ctx.r4.u64 = kRequest;
    GUEST_FUNC(T_Snd_SetVoice)(ctx, g_memory);
    Says("f", "MP_DOGS_INBOUND\x15me^7");
    ctx = {}; ctx.r3.u64 = 104; ctx.r5.u64 = 44100;
    GUEST_FUNC(T_Snd_MakeVoice)(ctx, g_memory);
    const auto submit = [] { g_data = 0; PPCContext c{}; c.r3.u64 = g_source; c.r4.u64 = 0x400; GUEST_FUNC(T_Snd_SubmitStream)(c, g_memory); return g_data && *g_place == At::Controller; };
    assert(submit());
    Says("f", "MP_DOGS_INBOUND\x15you^7");
    assert(submit());                                           // the rest of the same line
    assert(!Hears(2));
}

int main()
{
    for (const auto body : { Callers, Nobody, NoMatch, MineAndTheirs, Theirs, SameName, OtherCommands, Order, Ahead, Behind, Before, NoTeams, AnotherServer }) Alone(body);
    Players({ "me", "you" });
    const auto mine = [] { for (const char* key : kKeys) Says("f", std::string(key) + "\x15me^7"); };
    for (const char* faction : { "US", "RU", "GE", "JP" })
    {
        mine();
        for (const char* line : { "ourradaronline", "friendlyartillery", "friendlydogs" })
            assert(Plays((std::string(faction) + "_1mc_" + line).c_str(), 104));
    }
    assert(g_rate == 44065 && *g_gain == 0.25f);
    for (const char* line : { "radar", "enemyradar", "artillery", "enemyartillery", "dogsupport", "enemydogs" })
        assert(!Plays((std::string("US_1mc_") + line).c_str(), 104));
    assert(!Plays("US_1mc_victory", 104) && !Plays("us_1mc_radar2", 105) && !Plays("radar", 104));
    // A headshot's, and not the next of that alias.
    assert(Plays("bullet_impact_headshot_helmet", 3, true, false));
    assert(!Plays("bullet_impact_headshot_helmet", 3, false, false));
    // Another voice where one's was.
    mine(); mine();
    assert(Plays("US_1mc_ourradaronline", 104));
    assert(!Plays("music", 7));
    g_volume = 3;
    assert(Plays("US_1mc_ourradaronline", 113) && *g_gain == 1);
    g_on = false;
    assert(!Plays("US_1mc_ourradaronline", 104));
}
