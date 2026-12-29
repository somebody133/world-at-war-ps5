// Voice chat on a PlayStation 5 (runtime/ps5/voice.h) over stand-ins for the
// console's microphone and speakers: when the microphone is open, where the
// sound goes, and that it arrives whole.
#include "runtime/ps5/pad_sounds.h"
#include "runtime/ps5/voice.h"
#include "runtime/kernel/kernel.h"
#include "runtime/online/service.h"
#include "runtime/voice/link.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

namespace
{
    using namespace std::chrono_literals;
    std::mutex g_lock;
    std::atomic<int> g_open{ 0 }, g_silent{ 0 }, g_output{ 4 }, g_opens{ 0 };
    std::atomic<bool> g_refuseBlocks{ false };
    std::atomic<bool> g_refuse{ false }, g_noSpeaker{ false }, g_loud{ true };
    std::vector<int16_t> g_said[8];              // by port
    std::deque<online::Datagram> g_in;
    std::atomic<size_t> g_sent{ 0 };
    std::vector<uint64_t> g_rooms;
    uint32_t g_at = 0;

    struct Wire final : online::Service
    {
        bool Start() override { return true; }
        uint64_t LocalId() override { return 1; }
        uint64_t Account() override { return 1; }
        std::string LocalName() override { return "x"; }
        bool Send(uint64_t, uint16_t, uint16_t, const void*, size_t) override { g_sent++; return true; }
        bool Broadcast(uint16_t, uint16_t, const void*, size_t) override { return true; }
        bool Receive(uint16_t, online::Datagram& out) override
        {
            std::lock_guard lock(g_lock);
            if (g_in.empty()) return false;
            out = g_in.front(); g_in.pop_front();
            return true;
        }
    } g_wire;

    template <typename F> void Until(F done) { for (int i = 0; i < 5000 && !done(); i++) std::this_thread::sleep_for(1ms); assert(done()); }

    double Strength(const std::vector<int16_t>& x, double f)
    {
        double re = 0, im = 0, all = 0;
        for (size_t i = 0; i < x.size(); i++) { re += x[i] * std::cos(2 * M_PI * f * i / 48000); im += x[i] * std::sin(2 * M_PI * f * i / 48000); all += double(x[i]) * x[i]; }
        return (re * re + im * im) * 2 / (double(x.size()) * all + 1);
    }
}

online::Service* online::Started() { return &g_wire; }
std::vector<uint64_t> kernel::VoiceRooms() { std::lock_guard lock(g_lock); return g_rooms; }

extern "C"
{
    int sceUserServiceGetInitialUser(int32_t* user) { *user = 100; return 0; }
    int sceAudioInInit(void) { return int(0x8026000E); }
    int sceAudioInOpen(int32_t user, int32_t type, int32_t, uint32_t grain, uint32_t rate, uint32_t format)
    {
        assert(user == 100 && grain == 256 && format == 0);
        if (g_refuse || rate != 48000 || type != 0) return -1;
        assert(++g_open == 1);
        g_opens++;
        return 5;
    }
    int sceAudioInInput(int32_t port, void* out)
    {
        assert(port == 5 && g_open);
        auto* samples = static_cast<int16_t*>(out);
        for (int i = 0; i < 256; i++, g_at++) samples[i] = g_loud ? int16_t(9000 * std::sin(2 * M_PI * 440 * g_at / 48000)) : int16_t(0);
        std::this_thread::sleep_for(500us);
        return 256;
    }
    int sceAudioInGetSilentState(int32_t) { return g_silent; }
    int sceAudioInClose(int32_t port) { assert(port == 5); g_open--; return 0; }
    int sceAudioOutInit(void) { return int(0x8026000E); }
    int sceAudioOutOpen(int32_t user, int32_t type, int32_t, uint32_t grain, uint32_t rate, uint32_t format)
    {
        assert(user == 100 && grain == 256 && rate == 48000 && format == 0 && (type == 2 || type == 4));
        return g_noSpeaker ? -1 : type;
    }
    int sceAudioOutOutput(int32_t port, const void* samples)
    {
        std::this_thread::sleep_for(500us);
        if (g_refuseBlocks) return -1;
        std::lock_guard lock(g_lock);
        const auto* s = static_cast<const int16_t*>(samples);
        g_said[port].insert(g_said[port].end(), s, s + 256);
        return 0;
    }
    int sceAudioOutGetPortState(int32_t, void* state) { std::memset(state, 0, 32); *static_cast<uint8_t*>(state) = uint8_t(g_output); return 0; }
    int sceAudioOutClose(int32_t) { return 0; }
}

// The title's own sounds, with voice chat off and then beside a voice.
static void PadSounds()
{
    using namespace ps5::voice;
    Until([] { return SpeakerOpen(); });
    // Half a second of `f` from a decoder that runs at 24 kHz in stereo.
    const auto sound = [](uint32_t source, double f, ps5::pad_sounds::Place* place = nullptr) {
        for (int block = 0; block < 25; block++)
        {
            uint8_t raw[480 * 4];
            for (int i = 0; i < 480; i++)
            {
                const auto v = uint16_t(int16_t(8000 * std::sin(2 * M_PI * f * (block * 480 + i) / 24000)));
                for (int c = 0; c < 2; c++) { raw[i * 4 + c * 2] = uint8_t(v >> 8); raw[i * 4 + c * 2 + 1] = uint8_t(v); }
            }
            ps5::pad_sounds::Take(source, raw, 480, 2, 24000, 1, place);
        }
        ps5::pad_sounds::End(source);
    };
    const auto heard = [](int port) {
        std::lock_guard lock(g_lock);
        std::vector<int16_t> x;
        for (const int16_t s : g_said[port]) if (s || !x.empty()) x.push_back(s);
        while (!x.empty() && !x.back()) x.pop_back();
        return x;
    };
    float tv[512] = {};
    const auto quiet = [&] { MixInto(tv, 256); for (const float x : tv) assert(x == 0); };
    for (const int port : { 4, 2 })
    {
        g_output = port == 2 ? 0x40 : 4;
        std::this_thread::sleep_for(100ms);
        { std::lock_guard lock(g_lock); for (auto& said : g_said) said.clear(); }
        sound(1, 700);
        Until([&] { quiet(); return heard(port).size() > 23900; });
        std::this_thread::sleep_for(20ms);
        const auto x = heard(port);
        std::printf("a sound for the controller: %zu samples, %.3f of it is the tone\n", x.size(), Strength(x, 700));
        assert(x.size() < 24100 && Strength(x, 700) > 0.99);
        assert(heard(6 - port).empty() && !g_open);      // the microphone stays shut
    }
    g_output = 4;
    // One that waits is held whole, then heard whole where it was said to be;
    // from the television after a tenth of a second of nobody saying.
    for (const auto to : { ps5::pad_sounds::At::Controller, ps5::pad_sounds::At::Television, ps5::pad_sounds::At::Waits })
    {
        { std::lock_guard lock(g_lock); for (auto& said : g_said) said.clear(); }
        static ps5::pad_sounds::Place place;
        place = ps5::pad_sounds::At::Waits;
        const auto began = std::chrono::steady_clock::now();
        sound(3, 700, &place);
        for (int i = 0; i < 4; i++) { quiet(); std::this_thread::sleep_for(12ms); }
        assert(heard(4).empty() || std::chrono::steady_clock::now() - began > 100ms);
        if (to != ps5::pad_sounds::At::Waits) place = to;
        size_t onTv = 0;
        if (to == ps5::pad_sounds::At::Controller) { Until([&] { quiet(); return heard(4).size() > 23900; }); continue; }
        Until([&] {
            MixInto(tv, 256);
            for (int i = 0; i < 512; i += 2) onTv += tv[i] != 0;
            std::fill(std::begin(tv), std::end(tv), 0.0f);
            std::this_thread::sleep_for(1ms);
            return onTv > 23500;
        });
        assert(heard(4).empty() && SpeakerOpen() && place == ps5::pad_sounds::At::Television);
        if (to == ps5::pad_sounds::At::Waits) assert(std::chrono::steady_clock::now() - began >= 100ms);
        for (int i = 0; i < 20; i++) MixInto(tv, 256);
        std::fill(std::begin(tv), std::end(tv), 0.0f);
    }
    // The port stops taking blocks: the television has the sound, whole but
    // for the block that was refused.
    g_refuseBlocks = true;
    sound(2, 700);
    size_t onTv = 0, still = 0;
    Until([&] {
        MixInto(tv, 256);
        size_t more = 0;
        for (int i = 0; i < 512; i += 2) more += tv[i] != 0;
        onTv += more;
        still = more || !onTv ? 0 : still + 1;
        std::fill(std::begin(tv), std::end(tv), 0.0f);
        return still > 3;
    });
    assert(onTv > 23500);
    assert(!SpeakerOpen());
    g_refuseBlocks = false;
    Shut();
    Begin();
    Until([] { return SpeakerOpen(); });
}

int main()
{
    using namespace ps5::voice;
    unsetenv("MW2_VOICE");
    Begin();
    assert(!On() && !g_open);
    PadSounds();
    { std::lock_guard lock(g_lock); for (auto& said : g_said) said.clear(); }

    // Hearing himself, with voice chat off: the tone comes back as it was.
    StartTest();
    assert(Testing() == Test::Recording);
    Until([] { return Testing() == Test::Playing; });
    Until([] { return Testing() == Test::Idle && !g_open; });
    {
        std::lock_guard lock(g_lock);
        std::vector<int16_t> middle;
        for (const int16_t x : g_said[4]) if (x || !middle.empty()) middle.push_back(x);
        middle.erase(middle.begin(), middle.begin() + 24000);
        middle.resize(48000);
        std::printf("hear yourself: %.3f of it is the tone\n", Strength(middle, 440));
        assert(Strength(middle, 440) > 0.97 && g_said[2].empty() && !g_sent);
        g_said[4].clear();
    }

    // On, and nobody to hear: the microphone stays shut.
    SetOn(true);
    { std::lock_guard lock(g_lock); g_rooms = { 7 }; }
    std::this_thread::sleep_for(300ms);
    assert(!g_open && !Others());
    // Somebody: his word is from voice/link.h, his speech from a Talker.
    const auto word = [] { std::lock_guard lock(g_lock); g_in.push_back({ 2, 57, 57, { 'R', 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 7 } }); };
    word();
    Until([] { return Others() == 1 && g_open && g_sent > 20; });
    // His microphone's button.
    g_silent = 4;
    Until([] { return State() == Microphone::Muted; });
    std::this_thread::sleep_for(20ms);
    const size_t before = g_sent;
    std::this_thread::sleep_for(100ms);
    assert(g_sent == before);
    g_silent = 0;
    Until([&] { return g_sent > before && State() == Microphone::Working; });

    // What the other says, from the controller, then a headset, then the television.
    voice::Talker talker;
    talker.Bundle(1);
    std::atomic<bool> talking{ true };
    std::thread other([&] {
        std::vector<int16_t> tone(960);
        std::vector<uint8_t> packet;
        uint32_t at = 0;
        while (talking)
        {
            for (int16_t& x : tone) x = int16_t(9000 * std::sin(2 * M_PI * 600 * at++ / 48000));
            if (talker.Take(tone.data(), 960, packet)) { std::lock_guard lock(g_lock); g_in.push_back({ 2, 57, 57, packet }); }
            word();
            std::this_thread::sleep_for(2ms);
        }
    });
    const auto hears = [](int port) {
        std::lock_guard lock(g_lock);
        for (auto& said : g_said) if (said.size() > 9600) said.erase(said.begin(), said.end() - 9600);
        return g_said[port].size() >= 9600 && Strength(g_said[port], 600) > 0.8;
    };
    Until([&] { return hears(4); });
    g_output = 0x40;
    Until([&] { return hears(2); });
    float tv[512] = {};
    MixInto(tv, 256);
    for (const float x : tv) assert(x == 0);
    SetOnTv(true);
    Until([&] { MixInto(tv, 256); float peak = 0; for (const float x : tv) peak = std::max(peak, std::fabs(x)); std::fill(std::begin(tv), std::end(tv), 0.0f); return peak > 0.1f; });
    SetOnTv(false);

    // Off shuts it all.
    SetOn(false);
    Until([] { return !g_open && !Others(); });
    talking = false;
    other.join();
    const size_t last = g_sent;
    std::this_thread::sleep_for(50ms);
    assert(g_sent == last);

    // A console that will not: said, and the test ends.
    g_refuse = true;
    StartTest();
    Until([] { return Testing() == Test::Idle && State() == Microphone::Refused; });
    g_refuse = false;
    Shut();
    // No sound output on the controller: the television has it.
    g_noSpeaker = true;
    StartTest();
    Until([] { return Testing() == Test::Playing; });
    float peak = 0;
    Until([&] { MixInto(tv, 256); for (float& x : tv) { peak = std::max(peak, std::fabs(x)); x = 0; } return Testing() == Test::Idle; });
    assert(peak > 0.1f);
    Shut();
    std::printf("ps5 voice ok, the microphone opened %d times\n", g_opens.load());
}
