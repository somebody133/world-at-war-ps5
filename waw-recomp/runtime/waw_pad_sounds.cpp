// Which of World at War's sounds go to the PlayStation 5's controller: the
// headshot's, which only who made it hears, and the announcer's lines as one of
// the three kill streaks is called in, for the player who called it. That one
// is earned, a team mate's and the enemy's are told from the television.
//
// The line itself does not say whose it is, and with teams the whole team hears
// it. A text the server sends with it does ("... called in a recon plane"), by
// the caller's name: it comes right behind the sound's own command, or seconds
// before it where the announcer is still at another line. So what the client
// has received is read ahead each time it carries a command out, and a voice
// whose text is not there yet is held back for a moment (ps5/pad_sounds.h).
// Each text counts for one voice. Whatever is not certain is the television's.
//
// A sound is known by its alias as its voice is set, and from there by the
// voice's number and then its XAudio source voice, up to the data that is
// submitted for it. The decoder goes by that data (apu/xma.cpp).
#include "waw_pad_sounds.h"
#include <ppc_recomp_shared.h>
#include "title.h"

#if defined(MW2_PS5) && defined(T_Snd_SetVoice)
#include "apu/xma.h"
#include "ps5/pad_sounds.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <iterator>
#include <mutex>
#include <deque>
#include <cstring>
#include <strings.h>

namespace
{
    using Clock = std::chrono::steady_clock;
    constexpr uint32_t kVoices = 128;               // the title has 114

    // A voice for the controller: `asks` until its first data, for a line that
    // may be another player's, and from then where it goes.
    struct Voice { const char* name = nullptr; uint32_t source = 0, rate = 0; bool asks = false; ps5::pad_sounds::Place* place = nullptr; };
    std::mutex g_lock;
    std::array<Voice, kVoices> g_voices;            // a name: it is for the controller
    std::array<std::atomic<bool>, kVoices> g_ours{};
    std::array<std::atomic<float>, kVoices> g_gains{};
    // The announcer's lines, and the text that tells who called each in.
    constexpr const char* kStreaks[] = { "ourradaronline", "friendlyartillery", "friendlydogs" };
    constexpr const char* kCalls[] = { "MP_WAR_RADAR_ACQUIRED", "MP_WAR_ARTILLERY_INBOUND", "MP_DOGS_INBOUND" };
    constexpr size_t kKinds = std::size(kStreaks);
    // The announcer takes three seconds for each line that waits. A voice's
    // own text that comes later than it was held for still is that voice's.
    constexpr auto kHolds = std::chrono::seconds(15), kLate = std::chrono::seconds(2);
    struct Call { bool mine; Clock::time_point at; };
    struct Waits { ps5::pad_sounds::Place* place; Clock::time_point at; };
    std::array<std::deque<Call>, kKinds> g_calls;       // no voice yet, the oldest first
    std::array<std::deque<Waits>, kKinds> g_waits;      // no text yet
    std::array<ps5::pad_sounds::Place, 64> g_places;    // a sound may outlast its voice
    size_t g_nextPlace = 0;
    int64_t g_read = -1;                                // the last of the server's commands looked at
    uint32_t g_headshot = 0;
    Clock::time_point g_headshotAt{};

    uint32_t Word(const uint8_t* base, uint32_t at) { return __builtin_bswap32(*reinterpret_cast<const uint32_t*>(base + at)); }

    // Whether `caller` is the player: 0 no, 1 yes, 2 it may be another of that name.
    int Mine(const uint8_t* base, std::string_view caller)
    {
        const uint32_t game = Word(base, T_DATA_ClientGamePtr);
        if (game < 0x40000000u || game >= 0xC0000000u) return 0;
        const uint32_t self = Word(base, game);
        bool mine = false, others = false;
        for (uint32_t i = 0; i < T_CG_PLAYER_COUNT; i++)
        {
            const uint32_t player = game + T_CG_PLAYERS + i * T_CG_PLAYER_SIZE;
            const char* name = reinterpret_cast<const char*>(base + player + T_CG_PLAYER_NAME);
            if (Word(base, player) && waw::IsNamed(caller, { name, strnlen(name, 64) })) (i == self ? mine : others) = true;
        }
        return !mine ? 0 : others ? 2 : 1;
    }

    // Whether the mode has teams, for what this client knows of it.
    bool HasTeams(const uint8_t* base)
    {
        const uint32_t match = Word(base, T_DATA_ClientMatchPtr);
        return match < 0x40000000u || match >= 0xC0000000u || std::memcmp(base + match + T_MATCH_GAME_TYPE, "dm", 3) != 0;
    }

    // The announcer's line `name` is, without the voice of its faction.
    const char* Streak(const char* name)
    {
        for (const char* faction : { "US_1mc_", "RU_1mc_", "GE_1mc_", "JP_1mc_" })
            if (!strncasecmp(name, faction, 7))
                for (const char* line : kStreaks)
                    if (!strcasecmp(name + 7, line)) return line;
        return nullptr;
    }

    const char* WantedLocked(const uint8_t* base, uint32_t alias)
    {
        if (alias == g_headshot && Clock::now() - g_headshotAt < std::chrono::seconds(1)) { g_headshot = 0; return "headshot"; }
        const uint32_t name = Word(base, alias);
        return name ? Streak(reinterpret_cast<const char*>(base + name)) : nullptr;
    }

    template <typename T> void Forget(std::deque<T>& of, Clock::duration after)
    {
        while (!of.empty() && Clock::now() - of.front().at > after) of.pop_front();
    }

    // Where the voice of `name` goes: null for the television, for certain.
    ps5::pad_sounds::Place* PlaceLocked(const uint8_t* base, const char* name)
    {
        using ps5::pad_sounds::At;
        using ps5::pad_sounds::Place;
        const size_t kind = size_t(std::find(std::begin(kStreaks), std::end(kStreaks), name) - std::begin(kStreaks));
        Place& place = g_places[g_nextPlace++ % g_places.size()];
        place = At::Controller;
        // Without teams the line is told to its caller alone.
        if (kind == kKinds || !HasTeams(base)) return &place;
        auto& calls = g_calls[kind];
        Forget(calls, kHolds);
        if (!calls.empty())
        {
            const bool mine = calls.front().mine;
            calls.pop_front();
            return mine ? &place : nullptr;
        }
        place = At::Waits;
        g_waits[kind].push_back({ &place, Clock::now() });
        return &place;
    }

    void CalledLocked(size_t kind, bool mine)
    {
        using ps5::pad_sounds::At;
        using ps5::pad_sounds::Place;
        auto& waits = g_waits[kind];
        Forget(waits, kLate);
        if (waits.empty()) { g_calls[kind].push_back({ mine, Clock::now() }); return; }
        At waiting = At::Waits;
        waits.front().place->compare_exchange_strong(waiting, mine ? At::Controller : At::Television);
        waits.pop_front();
    }

    void Submitted(const uint8_t* base, uint32_t source, uint32_t packet)
    {
        if (!source || !packet || !ps5::pad_sounds::On()) return;
        const uint32_t data = Word(base, packet), bytes = Word(base, packet + 4);
        if (!data || !bytes || bytes > 16u << 20) return;
        std::lock_guard lock(g_lock);
        for (uint32_t i = 0; i < kVoices; i++)
            if (Voice& voice = g_voices[i]; voice.name && voice.source == source)
            {
                if (voice.asks && !(voice.place = PlaceLocked(base, voice.name))) { voice = {}; g_ours[i] = false; break; }
                voice.asks = false;
                apu::xma::ToController(data, bytes, &g_gains[i], voice.rate, voice.place);
                return;
            }
        apu::xma::ToMix(data, bytes);
    }
}

const char* waw::CalledIn(std::string_view text, std::string_view& caller)
{
    constexpr char kKey = 0x14, kPiece = 0x15;
    if (text.starts_with(kKey)) text.remove_prefix(1);
    const size_t end = text.find(kPiece);
    if (end == text.npos) return nullptr;
    for (size_t i = 0; i < kKinds; i++)
        if (text.substr(0, end) == kCalls[i])
        {
            text.remove_prefix(end + 1);
            caller = text.substr(0, std::min(text.find(kPiece), text.find(kKey)));
            if (caller.ends_with("^7")) caller.remove_suffix(2);
            return kStreaks[i];
        }
    return nullptr;
}

bool waw::IsNamed(std::string_view caller, std::string_view name)
{
    if (name.empty() || !caller.ends_with(name)) return false;
    const std::string_view tag = caller.substr(0, caller.size() - name.size());
    // A tag has at most four letters, and no bracket of its own.
    return tag.empty() || (tag.size() >= 3 && tag.size() <= 6 && tag.front() == '[' && tag.find(']') == tag.size() - 1);
}

void waw::ServerSays(const uint8_t* base)
{
    const uint32_t link = Word(base, T_DATA_ClientLinkPtr);
    if (link < 0x40000000u || link >= 0xC0000000u || !ps5::pad_sounds::On()) return;
    // The one now carried out was the last fetched; those behind it up to the
    // newest have been received.
    const int64_t fetched = int32_t(Word(base, link + T_LINK_CMD_FETCHED)), newest = int32_t(Word(base, link + T_LINK_CMD_NEWEST));
    std::lock_guard lock(g_lock);
    if (newest < g_read)                                // another server's
    {
        for (auto& calls : g_calls) calls.clear();
        g_read = -1;
    }
    for (int64_t n = std::max({ g_read, fetched - 1, newest - T_LINK_CMD_COUNT }) + 1; n <= newest; n++)
    {
        const char* at = reinterpret_cast<const char*>(base + link + T_LINK_CMDS + uint32_t(n % T_LINK_CMD_COUNT) * T_LINK_CMD_SIZE);
        std::string_view text(at, strnlen(at, T_LINK_CMD_SIZE)), caller;
        if (!text.starts_with("f \"")) continue;
        text.remove_prefix(3);
        text = text.substr(0, text.rfind('"'));
        if (const char* said = CalledIn(text, caller))
            CalledLocked(size_t(std::find(std::begin(kStreaks), std::end(kStreaks), said) - std::begin(kStreaks)), Mine(base, caller) == 1);
    }
    g_read = newest;
}

void waw::HeadshotIs(uint32_t alias)
{
    if (!alias) return;
    std::lock_guard lock(g_lock);
    g_headshot = alias;
    g_headshotAt = Clock::now();
}

GUEST_HOOK(T_Snd_SetVoice)
{
    if (const uint32_t number = ctx.r3.u32, request = ctx.r4.u32; number < kVoices && request && ps5::pad_sounds::On())
    {
        const uint32_t alias = Word(base, request);
        std::lock_guard lock(g_lock);
        const char* name = alias ? WantedLocked(base, alias) : nullptr;
        g_voices[number] = { name };
        g_voices[number].asks = name != nullptr;
        g_gains[number] = 1.0f;
        g_ours[number] = name != nullptr;
    }
    GUEST_ORIG(T_Snd_SetVoice)(ctx, base);
}

GUEST_HOOK(T_Snd_MakeVoice)
{
    const uint32_t number = ctx.r3.u32, rate = ctx.r5.u32;
    GUEST_ORIG(T_Snd_MakeVoice)(ctx, base);
    const uint32_t source = ctx.r3.u32;
    if (!source || !ps5::pad_sounds::On()) return;
    std::lock_guard lock(g_lock);
    // Its memory may have been another's.
    for (Voice& voice : g_voices)
        if (voice.source == source) voice.source = 0;
    if (number >= kVoices || !g_voices[number].name) return;
    g_voices[number].source = source;
    g_voices[number].rate = rate >= 8000 && rate <= 96000 ? rate : 0;
}

GUEST_HOOK(T_Snd_SubmitLoaded)
{
    Submitted(base, ctx.r3.u32, ctx.r4.u32);
    GUEST_ORIG(T_Snd_SubmitLoaded)(ctx, base);
}

GUEST_HOOK(T_Snd_SubmitStream)
{
    Submitted(base, ctx.r3.u32, ctx.r4.u32);
    GUEST_ORIG(T_Snd_SubmitStream)(ctx, base);
}

// The menu's sliders and all else that makes it louder or quieter.
GUEST_HOOK(T_Snd_Volume)
{
    const uint32_t at = ctx.r3.u32 - T_DATA_SndVoices;
    GUEST_ORIG(T_Snd_Volume)(ctx, base);
    if (const uint32_t number = at / T_SND_VOICE_SIZE; at % T_SND_VOICE_SIZE == 0 && number < kVoices && g_ours[number])
        if (const double volume = ctx.f1.f64; volume >= 0) g_gains[number] = float(volume < 1 ? volume : 1);
}
#endif
