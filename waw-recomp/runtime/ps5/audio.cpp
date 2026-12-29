// The title's mix to the console's main output (ps5.h).
#ifdef MW2_PS5
#include "ps5.h"
#include "voice.h"
#include "../log.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

extern "C"
{
    int sceAudioOutInit(void);
    int sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t grain, uint32_t rate, uint32_t format);
    int sceAudioOutOutput(int32_t port, const void* samples);
    int sceAudioOutClose(int32_t port);
}

namespace
{
    constexpr uint32_t kGrain = 256;
    constexpr uint32_t kGuestChannels = 6, kOutChannels = 2;
    constexpr uint32_t kBlocks = 64;            // 341 ms, more than the mixer ever leaves (apu/audio.cpp)
    constexpr int32_t kSystemUser = 0xFF;
    constexpr uint32_t kFloatStereo = 4;
    constexpr int kAlreadyInitialised = int(0x8026000E);

    alignas(64) float g_ring[kBlocks][kGrain * kOutChannels];
    // Blocks written and played since the start. One writer (the mixer's
    // thread) and one reader (Play).
    std::atomic<uint64_t> g_written{ 0 }, g_played{ 0 };
    std::atomic<uint64_t> g_underruns{ 0 };
    std::atomic<bool> g_running{ false };
    std::mutex g_openLock;
    std::thread g_thread;
    int32_t g_port = -1;

    void Play()
    {
        alignas(64) static float block[kGrain * kOutChannels];
        bool failing = false, began = false;
        while (g_running.load(std::memory_order_relaxed))
        {
            const uint64_t at = g_played.load(std::memory_order_relaxed);
            const bool have = at < g_written.load(std::memory_order_acquire);
            if (have)
            {
                std::memcpy(block, g_ring[at % kBlocks], sizeof block);
                g_played.store(at + 1, std::memory_order_release);
                began = true;
            }
            else
            {
                std::memset(block, 0, sizeof block);
                if (began) g_underruns.fetch_add(1, std::memory_order_relaxed);
            }
            ps5::voice::MixInto(block, kGrain);
            // Waits until the block before has begun: the device's own clock.
            const int result = sceAudioOutOutput(g_port, block);
            if (result >= 0) { failing = false; continue; }
            if (!failing) LOGW("ps5: the audio output refused a block (%08X)", unsigned(result));
            failing = true;
            std::this_thread::sleep_for(std::chrono::microseconds(5333));
        }
        sceAudioOutOutput(g_port, nullptr);      // the block still playing
    }
}

bool ps5::audio::Open()
{
    std::lock_guard lock(g_openLock);
    if (g_port >= 0) return true;
    if (const int result = sceAudioOutInit(); result < 0 && result != kAlreadyInitialised)
    {
        LOGW("ps5: sceAudioOutInit: %08X", unsigned(result));
        return false;
    }
    g_port = sceAudioOutOpen(kSystemUser, 0, 0, kGrain, 48000, kFloatStereo);
    if (g_port < 0)
    {
        LOGW("ps5: sceAudioOutOpen: %08X", unsigned(g_port));
        g_port = -1;
        return false;
    }
    g_written = g_played = g_underruns = 0;
    g_running = true;
    g_thread = std::thread(Play);
    return true;
}

void ps5::audio::Close()
{
    std::lock_guard lock(g_openLock);
    if (g_port < 0) return;
    g_running = false;
    g_thread.join();
    sceAudioOutClose(g_port);
    g_port = -1;
}

void ps5::audio::Write(const float* samples, uint32_t frames)
{
    if (!g_running.load(std::memory_order_relaxed)) return;
    // 5.1 in the title's order (L, R, C, LFE, Ls, Rs), folded as the Android
    // build folds it (android/audio.cpp).
    constexpr float kCentre = 0.7071f, kSurround = 0.7071f, kLfe = 0.5f;
    for (; frames >= kGrain; frames -= kGrain)
    {
        const uint64_t at = g_written.load(std::memory_order_relaxed);
        if (at - g_played.load(std::memory_order_acquire) >= kBlocks) return;
        float* out = g_ring[at % kBlocks];
        for (uint32_t i = 0; i < kGrain; i++, samples += kGuestChannels)
        {
            const float shared = kCentre * samples[2] + kLfe * samples[3];
            *out++ = std::clamp(samples[0] + shared + kSurround * samples[4], -1.0f, 1.0f);
            *out++ = std::clamp(samples[1] + shared + kSurround * samples[5], -1.0f, 1.0f);
        }
        g_written.store(at + 1, std::memory_order_release);
    }
}

uint32_t ps5::audio::QueuedFrames()
{
    const uint64_t played = g_played.load(std::memory_order_acquire);
    const uint64_t written = g_written.load(std::memory_order_acquire);
    return uint32_t(written - std::min(played, written));
}

uint64_t ps5::audio::Underruns() { return g_underruns.load(std::memory_order_relaxed); }
#endif  // MW2_PS5
