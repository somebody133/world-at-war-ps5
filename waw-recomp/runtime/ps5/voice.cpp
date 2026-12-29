// Voice chat's devices and threads (voice.h).
//
// AudioIn's calls and the port types are as PS5_RetroArch uses them
// (src/microphone_ps5.cpp and src/pad_speaker_ps5.cpp, GPL-3.0-or-later),
// which has run them on firmware 13.60. The SDK has no stub for libSceAudioIn;
// a title's link brings its own (tests/ps5/title/audio_in_stub.c).
#ifdef MW2_PS5
#include "voice.h"
#include "pad_sounds.h"
#include "../env.h"
#include "../kernel/kernel.h"
#include "../log.h"
#include "../online/service.h"
#include "../voice/engine.h"
#include "../voice/link.h"

#include <pthread.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

extern "C"
{
    int sceUserServiceGetInitialUser(int32_t* user);
    int sceAudioInInit(void);
    int sceAudioInOpen(int32_t user, int32_t type, int32_t index, uint32_t grain, uint32_t rate, uint32_t format);
    int sceAudioInInput(int32_t port, void* samples);
    int sceAudioInGetSilentState(int32_t port);
    int sceAudioInClose(int32_t port);
    int sceAudioOutInit(void);
    int sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t grain, uint32_t rate, uint32_t format);
    int sceAudioOutOutput(int32_t port, const void* samples);
    int sceAudioOutGetPortState(int32_t port, void* state);
    int sceAudioOutClose(int32_t port);
}

namespace
{
    using Clock = std::chrono::steady_clock;
    using ps5::voice::Microphone;
    using ps5::voice::Test;

    constexpr uint32_t kGrain = 256, kWide = ::voice::kRate, kNarrow = 16000;
    constexpr uint32_t kMonoS16 = 0;
    constexpr int32_t kVoicePort = 2, kPadSpeakerPort = 4;
    // Why a microphone is silent (sceAudioInGetSilentState).
    constexpr int kNoDevice = 1, kMutedByUser = 4;
    constexpr uint32_t kTestSeconds = 3;
    constexpr int kFailures = 40;            // blocks in a row that a port may refuse
    // Opus wants more than a thread has by itself.
    constexpr size_t kStack = 512 * 1024;

    std::mutex g_lock;                       // everything below that is not atomic
    std::condition_variable g_wake;
    std::vector<pthread_t> g_threads;
    bool g_quit = false, g_started = false, g_speakStarted = false;
    ::voice::Link g_link;
    std::unique_ptr<::voice::Listener> g_listener;
    std::vector<float> g_tape;               // the test's, as it is to be heard
    size_t g_tapeAt = 0;
    std::atomic<uint32_t> g_others{ 0 };
    std::atomic<Test> g_test{ Test::Idle };
    std::atomic<Microphone> g_state{ Microphone::Closed };
    std::atomic<bool> g_speaking{ false };   // the controller's port takes the voices
    std::atomic<int> g_on{ -1 }, g_volume{ -1 }, g_tv{ -1 };   // -1: the settings have not been asked
    int Setting(std::atomic<int>& held, int (*read)())
    {
        int value = held.load(std::memory_order_relaxed);
        if (value < 0) held.store(value = read(), std::memory_order_relaxed);
        return value;
    }

    bool Talks() { return ps5::voice::On() && g_others; }
    bool WantsMicrophone() { return g_test == Test::Recording || (g_test == Test::Idle && Talks()); }
    bool VoicesToSpeaker() { return !ps5::voice::OnTv() && (g_test == Test::Playing || Talks()); }
    // Open all along for the title's own sounds, which cannot wait for it.
    bool WantsSpeaker() { return ps5::pad_sounds::On() || VoicesToSpeaker(); }

    bool User(int32_t& user) { return sceUserServiceGetInitialUser(&user) >= 0; }

    int32_t OpenMicrophone(uint32_t& rate)
    {
        const int started = sceAudioInInit();
        int32_t user = -1, port = -1;
        if (!User(user)) return -1;
        // Type 0 is the voice microphone and 1 the general one.
        for (const uint32_t r : { kWide, kNarrow })
            for (const int32_t type : { 0, 1 })
                if ((port = sceAudioInOpen(user, type, 0, kGrain, rate = r, kMonoS16)) >= 0)
                {
                    LOGI("voice: the microphone is open, %u Hz, 16-bit mono, %u samples a block (type %d)", r, kGrain, type);
                    return port;
                }
        LOGW("voice: the console would not open the microphone (%08X; start %08X)", unsigned(port), unsigned(started));
        return -1;
    }

    // What was recorded, as another player would have it.
    std::vector<float> Played(const std::vector<int16_t>& recorded, uint32_t rate)
    {
        ::voice::Talker talker(rate);
        ::voice::Listener listener;
        talker.Bundle(1);
        std::vector<uint8_t> packet;
        std::vector<float> out;
        const uint32_t turn = rate / 50;
        for (size_t at = 0; at + turn <= recorded.size() + rate / 4; at += turn)
        {
            std::vector<int16_t> block(turn);
            for (uint32_t i = 0; i < turn && at + i < recorded.size(); i++) block[i] = recorded[at + i];
            if (talker.Take(block.data(), turn, packet)) listener.Hear(1, packet.data(), packet.size());
            out.resize(out.size() + ::voice::kFrame);
            listener.Mix(out.data() + out.size() - ::voice::kFrame, ::voice::kFrame, 1);
        }
        return out;
    }

    void* Capture(void*)
    {
        std::unique_lock lock(g_lock);
        while (!g_quit)
        {
            g_wake.wait(lock, [] { return g_quit || WantsMicrophone(); });
            if (g_quit) break;
            lock.unlock();
            uint32_t rate = kWide;
            const int32_t port = OpenMicrophone(rate);
            lock.lock();
            if (port < 0)
            {
                g_state = Microphone::Refused;
                if (g_test == Test::Recording) g_test = Test::Idle;
                // Asked again now and then: a controller may be switched on later.
                g_wake.wait_for(lock, std::chrono::seconds(5), [] { return g_quit; });
                continue;
            }
            ::voice::Talker talker(rate);
            std::vector<uint8_t> packet;
            std::vector<int16_t> recorded;
            int said = -1, failures = 0;
            while (!g_quit && WantsMicrophone() && failures < kFailures)
            {
                lock.unlock();
                int16_t in[kGrain] = {};
                const int result = sceAudioInInput(port, in);      // waits for the samples
                const int silent = result >= 0 ? sceAudioInGetSilentState(port) : 0;
                if (result < 0)
                {
                    if (!failures++) LOGW("voice: the microphone gave nothing (%08X)", unsigned(result));
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                else
                    failures = 0;
                // Muted or gone: nothing of what it may still give is used.
                const bool quiet = result < 0 || silent < 0 || (silent & (kNoDevice | kMutedByUser));
                if (quiet) std::fill(std::begin(in), std::end(in), int16_t(0));
                if (result >= 0 && silent != said)
                {
                    said = silent;
                    LOGI("voice: microphone %s (state %d)", silent < 0 ? "state unknown" : silent & kNoDevice ? "not there"
                             : silent & kMutedByUser ? "muted on the controller" : "listening", silent);
                }
                g_state = result < 0 || silent < 0 ? Microphone::Refused : silent & kNoDevice ? Microphone::Missing
                        : silent & kMutedByUser ? Microphone::Muted : Microphone::Working;
                lock.lock();
                if (g_test == Test::Recording)
                {
                    if (result >= 0) recorded.insert(recorded.end(), in, in + kGrain);
                    if (recorded.size() < size_t(rate) * kTestSeconds) continue;
                    lock.unlock();
                    std::vector<float> tape = Played(recorded, rate);
                    recorded.clear();
                    lock.lock();
                    g_tape = std::move(tape);
                    g_tapeAt = 0;
                    g_test = Test::Playing;
                    talker.Break();
                    g_wake.notify_all();
                }
                else if (quiet)
                    talker.Break();
                else if (WantsMicrophone())
                {
                    talker.Bundle(g_link.Bundle());
                    lock.unlock();
                    const bool sends = talker.Take(in, kGrain, packet);
                    lock.lock();
                    if (auto* service = sends ? online::Started() : nullptr) g_link.Say(*service, packet);
                }
            }
            const bool broken = failures >= kFailures;
            if (broken && g_test == Test::Recording) g_test = Test::Idle;
            g_state = broken ? Microphone::Refused : Microphone::Closed;
            lock.unlock();
            sceAudioInClose(port);
            LOGI("voice: the microphone is closed");
            lock.lock();
            if (broken) g_wake.wait_for(lock, std::chrono::seconds(5), [] { return g_quit; });
        }
        return nullptr;
    }

    // What is to be heard now, mono at 48 kHz. False for silence.
    bool Heard(float* samples, uint32_t frames)
    {
        const float volume = float(ps5::voice::Volume()) / 100.0f;
        std::lock_guard lock(g_lock);
        bool any = false;
        if (g_test == Test::Playing)
        {
            for (uint32_t i = 0; i < frames; i++, g_tapeAt++)
                samples[i] = std::clamp(g_tapeAt < g_tape.size() ? g_tape[g_tapeAt] * volume : 0.0f, -0.95f, 0.95f);
            if (g_tapeAt >= g_tape.size()) { g_test = Test::Idle; g_tape.clear(); g_wake.notify_all(); }
            any = true;
        }
        else if (g_listener)
            any = g_listener->Mix(samples, frames, volume);
        return any;
    }

    // Whether a port's sound goes to a headset. The console says where in the
    // first word of the port's state; the rest is room for the whole of it.
    bool ToHeadset(int32_t port, int& output)
    {
        alignas(8) uint8_t state[64] = {};
        constexpr int kHeadphones = 0x40;
        output = sceAudioOutGetPortState(port, state) < 0 ? -1 : state[0] | state[1] << 8;
        return output >= 0 && (output & kHeadphones);
    }

    void* Speak(void*)
    {
        std::unique_lock lock(g_lock);
        int refusals = 0;
        while (!g_quit)
        {
            g_wake.wait(lock, [] { return g_quit || WantsSpeaker(); });
            if (g_quit) break;
            lock.unlock();
            sceAudioOutInit();               // once more does no harm
            int32_t user = -1, voice = -1, speaker = -1;
            if (User(user))
            {
                // The voice port follows a headset, whichever of the console's
                // sounds the player has it carry. The other is the speaker.
                voice = sceAudioOutOpen(user, kVoicePort, 0, kGrain, kWide, kMonoS16);
                speaker = sceAudioOutOpen(user, kPadSpeakerPort, 0, kGrain, kWide, kMonoS16);
            }
            LOGI("voice: headset port %08X, controller speaker %08X, %u Hz, %u samples a block", unsigned(voice), unsigned(speaker), kWide, kGrain);
            lock.lock();
            int said = -2, failures = 0;
            uint32_t blocks = 0;
            bool headset = false;
            g_speaking = voice >= 0 || speaker >= 0;
            while (!g_quit && WantsSpeaker() && g_speaking && failures < kFailures)
            {
                lock.unlock();
                if (voice >= 0 && blocks++ % 64 == 0)
                {
                    int output = -1;
                    headset = ToHeadset(voice, output);
                    if (output != said)
                    {
                        said = output;
                        LOGI("voice: what is for the controller is heard from the %s (output %X)",
                             headset ? "headset" : speaker >= 0 ? "controller" : "voice output", unsigned(output));
                    }
                }
                float samples[kGrain] = {};
                int16_t out[kGrain] = {};
                bool any = VoicesToSpeaker() && Heard(samples, kGrain);
                // A port that refuses gets no more of the title's sounds: they
                // are kept for the television.
                if (!failures && ps5::pad_sounds::Mix(samples, kGrain, ps5::pad_sounds::Of::Controller)) any = true;
                if (any)
                    for (uint32_t i = 0; i < kGrain; i++) out[i] = int16_t(std::lrint(samples[i] * 32767.0f));
                const int32_t port = (headset || speaker < 0) ? voice : speaker;
                const int result = sceAudioOutOutput(port, out);   // waits for the block before
                if (result < 0)
                {
                    if (!failures++) LOGW("voice: a block was refused (%08X)", unsigned(result));
                    std::this_thread::sleep_for(std::chrono::microseconds(5333));
                }
                else
                    failures = refusals = 0;
                lock.lock();
            }
            // Refused: the voices go to the television with the game (MixInto).
            const bool broken = failures >= kFailures || !g_speaking;
            g_speaking = false;
            lock.unlock();
            if (voice >= 0) sceAudioOutClose(voice);
            if (speaker >= 0) sceAudioOutClose(speaker);
            if (broken) LOGW("voice: the controller has no sound output; what is for it comes from the television");
            lock.lock();
            // Asked again now and then, less often each time.
            if (broken) g_wake.wait_for(lock, std::chrono::seconds(10 << std::min(refusals++, 4)), [] { return g_quit; });
        }
        return nullptr;
    }

    void* Carry(void*)
    {
        std::unique_lock lock(g_lock);
        while (!g_quit)
        {
            const bool on = ps5::voice::On();
            // Off, there is one last turn, which tells the others.
            lock.unlock();
            online::Service* service = online::Started();
            const std::vector<uint64_t> rooms = service && on ? kernel::VoiceRooms() : std::vector<uint64_t>{};
            lock.lock();
            if (service)
            {
                g_link.Step(*service, *g_listener, rooms, on, Clock::now());
                if (const uint32_t others = uint32_t(g_link.Others()); others != g_others)
                {
                    g_others = others;
                    g_wake.notify_all();
                }
            }
            // A stopped clock would make this spin; nothing waits on it for longer.
            g_wake.wait_for(lock, std::chrono::milliseconds(g_others ? 8 : 100), [] { return g_quit; });
        }
        return nullptr;
    }

    void StartLocked(bool speakerAlone = false)
    {
        g_quit = false;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, kStack);
        const auto start = [&](void* (*body)(void*)) {
            pthread_t thread;
            if (pthread_create(&thread, &attributes, body, nullptr) == 0) g_threads.push_back(thread);
            else LOGW("voice: no thread to run on");
        };
        if (!std::exchange(g_speakStarted, true)) start(Speak);
        if (!speakerAlone && !std::exchange(g_started, true))
        {
            if (!g_listener) g_listener = std::make_unique<::voice::Listener>();
            start(Capture);
            start(Carry);
        }
        pthread_attr_destroy(&attributes);
    }
}

bool ps5::voice::On() { return Setting(g_on, [] { return int(env::Flag("MW2_VOICE")); }) != 0; }
bool ps5::voice::OnTv() { return Setting(g_tv, [] { return int(env::Flag("MW2_VOICE_TV")); }) != 0; }
uint32_t ps5::voice::Volume()
{
    return uint32_t(Setting(g_volume, [] { return int(std::min<uint64_t>(env::Number("MW2_VOICE_VOLUME", 100), 400)); }));
}

void ps5::voice::Begin()
{
    if (!On() && !pad_sounds::On()) return;
    std::lock_guard lock(g_lock);
    StartLocked(!On());
}

void ps5::voice::SetOn(bool on)
{
    std::lock_guard lock(g_lock);
    g_on = on;
    if (on) StartLocked();
    g_wake.notify_all();
}

void ps5::voice::SetOnTv(bool tv)
{
    std::lock_guard lock(g_lock);
    g_tv = tv;
    g_wake.notify_all();
}

void ps5::voice::SetVolume(uint32_t percent) { g_volume = int(std::min<uint32_t>(percent, 400)); }

Microphone ps5::voice::State() { return g_state; }
uint32_t ps5::voice::Others() { return g_others; }
Test ps5::voice::Testing() { return g_test; }

void ps5::voice::StartTest()
{
    std::lock_guard lock(g_lock);
    if (g_test != Test::Idle) return;
    g_tape.clear();
    g_test = Test::Recording;
    StartLocked();
    g_wake.notify_all();
}

bool ps5::voice::SpeakerOpen() { return g_speaking; }

void ps5::voice::MixInto(float* stereo, uint32_t frames)
{
    const bool open = g_speaking;
    float samples[kGrain] = {};
    frames = std::min(frames, kGrain);
    bool any = (OnTv() || !open) && (Talks() || g_test == Test::Playing) && Heard(samples, frames);
    if (pad_sounds::Mix(samples, frames, open ? pad_sounds::Of::Television : pad_sounds::Of::All)) any = true;
    if (!any) return;
    for (uint32_t i = 0; i < frames * 2; i++) stereo[i] = std::clamp(stereo[i] + samples[i / 2], -1.0f, 1.0f);
}

void ps5::voice::Shut()
{
    std::vector<pthread_t> threads;
    {
        std::lock_guard lock(g_lock);
        g_quit = true;
        g_test = Test::Idle;
        g_started = g_speakStarted = false;
        threads.swap(g_threads);
        g_wake.notify_all();
    }
    for (const pthread_t thread : threads) pthread_join(thread, nullptr);
}
#endif  // MW2_PS5
