// The audio render driver: the 5.333 ms mixer cadence and the host output.
//
// Pacing is by the wall clock, with the device as the arbiter: when SDL's queue
// runs low the callback is pumped early (the device clock is a touch faster
// than ours, or a burst of output is due), and when it grows past a limit the
// frames are dropped (the device has stalled, or there is none); the callback
// still runs at the nominal rate either way, because the title's sound state
// machines advance inside it and a silent run must still finish its sounds.
#include <ppc_recomp_shared.h>
#include "audio.h"
#include "../audio_cushion.h"
#include "../diagnostics.h"
#include "../env.h"
#include "../guest.h"
#include "../log.h"
#include "../movie_trace.h"
#include "../crash.h"
#include "../platform.h"
#include "../kernel/kernel.h"
#include "../kernel/voice.h"
#include "../title.h"

#include "../away.h"

#ifdef MW2_PS5
#include "../ps5/ps5.h"
#endif
#include <cstdio>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

namespace
{
    using Clock = std::chrono::steady_clock;

    constexpr uint32_t kFrequency = 48000;
    constexpr uint32_t kChannels = 6;
    constexpr uint32_t kSamplesPerChannel = 256;
    constexpr uint32_t kFrameFloats = kChannels * kSamplesPerChannel;
    constexpr uint32_t kFrameBytes = kFrameFloats * sizeof(float);
    // 256 samples of 48000 a second. To the nanosecond: at 5333 microseconds
    // the mixer made 62 samples in a million more than a device plays.
    constexpr auto     kFrameInterval = std::chrono::nanoseconds(5333333);

    // Queue bounds on the host side, in frames of 5.333 ms.
    constexpr uint32_t kLowWaterFrames  = 3;    // pump early below this
    constexpr uint32_t kHighWaterFrames = 24;   // drop above this (128 ms)

    constexpr uint32_t kMaxClients = 8;
    constexpr uint32_t kHandleTag = 0x41550000u;
    // Twice what a guest thread gets: the mixer's frames are deep, and an
    // overflow here lands in whichever allocation sits below the stack.
    constexpr uint32_t kStackSize = 1024u * 1024u;

    struct Client
    {
        bool inUse = false;
        uint32_t callback = 0;
        uint32_t context = 0;
        Clock::time_point next{};
    };

    std::mutex g_lock;
    std::condition_variable g_wake;
    Client g_clients[kMaxClients];
    bool g_workerStarted = false;

    diag::Stat g_callbacks, g_frames, g_dropped, g_earlyPumps;   // the audio thread's
    std::atomic<bool> g_outputOpen{ false };

    // MW2_NO_AUDIO=1: no playback device; the mixer and the decoder still run.
    bool OutputDisabled()
    {
        static const bool off = env::Flag("MW2_NO_AUDIO");
        return off;
    }

    // MW2_AUDIO_DUMP=<file.wav>: the title's mix as it submits it, six
    // channels of 32-bit floats at 48 kHz, to check that a run nobody listens
    // to (a scripted one, a device on a desk, a PC with no sound device) has
    // sound and what kind. Every frame is in it, those the output had no
    // room for too. The header is rewritten every second of sound, because
    // a run ends by the process being killed.
    void Dump(uint32_t samplesGuestAddress)
    {
        static const char* path = diag::Text("MW2_AUDIO_DUMP");
        if (!path) return;
        static std::FILE* file = std::fopen(path, "wb");
        static uint32_t bytes = 0, frames = 0;
        if (!file)
        {
            static bool warned = false;
            if (!warned) { warned = true; LOGW("audio: could not write %s", path); }
            return;
        }
        // The host is little-endian, as the file is.
        struct [[gnu::packed]] Header
        {
            char riff[4]; uint32_t riffSize; char wave[4];
            char fmt[4]; uint32_t fmtSize; uint16_t tag, channels; uint32_t rate, byteRate;
            uint16_t blockAlign, bits; char data[4]; uint32_t dataSize;
        };
        // Six planes of 256 big-endian floats to interleaved host floats.
        const uint32_t* in = reinterpret_cast<const uint32_t*>(guest::Base() + samplesGuestAddress);
        float frame[kFrameFloats];
        for (uint32_t s = 0; s < kSamplesPerChannel; s++)
            for (uint32_t c = 0; c < kChannels; c++)
            {
                uint32_t bits; std::memcpy(&bits, &in[c * kSamplesPerChannel + s], 4);
                bits = __builtin_bswap32(bits);
                std::memcpy(&frame[s * kChannels + c], &bits, 4);
            }
        if (frames == 0) { const Header blank{}; std::fwrite(&blank, sizeof blank, 1, file); }
        std::fwrite(frame, sizeof(float), kFrameFloats, file);
        bytes += kFrameFloats * sizeof(float);
        if (frames++ % (48000 / kSamplesPerChannel) == 0)
        {
            const Header header{ { 'R', 'I', 'F', 'F' }, 36 + bytes, { 'W', 'A', 'V', 'E' },
                                 { 'f', 'm', 't', ' ' }, 16, 3 /* IEEE float */, uint16_t(kChannels), 48000,
                                 48000 * kChannels * 4, uint16_t(kChannels * 4), 32, { 'd', 'a', 't', 'a' }, bytes };
            std::fseek(file, 0, SEEK_SET);
            std::fwrite(&header, sizeof header, 1, file);
            std::fseek(file, 0, SEEK_END);
            std::fflush(file);
        }
    }

    void OpenOutput()
    {
#if defined(MW2_PS5)
        if (OutputDisabled()) { LOGI("audio: output disabled (MW2_NO_AUDIO)"); return; }
        if (!ps5::audio::Open()) { LOGW("audio: no output; frames are discarded"); return; }
        g_outputOpen = true;
        LOGI("audio: AudioOut open; feeding 5.1 float at 48 kHz, folded to stereo");
#else
        LOGI("audio: built without SDL; frames are discarded");
#endif
    }

    // Frames of 5.333 ms the host still holds, or 0 without a device.
    uint32_t QueuedFrames()
    {
#if defined(MW2_PS5)
        return ps5::audio::QueuedFrames();
#else
        return 0;
#endif
    }

    // The worker owns a guest stack and thread block: the callback is guest
    // code and reads its thread id out of r13 like any other.
    struct GuestCaller
    {
        uint32_t stackBase = 0, stackTop = 0, pcr = 0;

        bool Prepare()
        {
            stackBase = kernel::AllocateGuest(kStackSize, 0x1000);
            const uint32_t id = kernel::NewThreadId();
            pcr = kernel::CreateThreadBlock(id);
            if (!stackBase || !pcr) return false;
            // The console calls the render driver on hardware thread 4, and
            // World at War's XAudio (the first one, XDK 7645) depends on it:
            // it keeps its two frame buffers per processor, allocated for the
            // processors it was given threads on (one function: thread 4
            // when the title names none, and thread 4 alone, without a
            // thread, in the system's process), and the callback's thread
            // mixes the last stage into those of the processor in its KPCR
            // (one function, r13+268). Reporting 0 it found none: the frame
            // was null, its fields were read out of the guest's first page,
            // and the samples submitted were the buffer's five bytes on,
            // every float made of the bytes of two.
            *GuestPtr<uint8_t>(pcr + 268) = 4;   // KPCR.CurrentProcessorNumber
            stackTop = (stackBase + kStackSize - 0x100) & ~0xFu;
            return true;
        }

        void Call(uint32_t address, uint32_t a0)
        {
            PPCFunc* fn = kernel::GuestFunction(address);
            if (!fn)
            {
                static bool warned = false;
                if (!warned) { warned = true; LOGW("audio: no recompiled function at callback %08X", address); }
                return;
            }
            PPCContext ctx{};
            ctx.r1.u32 = stackTop;
            ctx.r13.u32 = pcr;
            ctx.r3.u32 = a0;
            ctx.fpscr.loadFromHost();
            fn(ctx, guest::Base());
        }
    };

    void WorkerMain()
    {
        crash::RegisterThread("audio worker");
        GuestCaller caller;
        if (!caller.Prepare()) { LOGE("audio: could not set up the worker's guest state"); return; }
        OpenOutput();

        Clock::time_point lastPump = Clock::now();
        for (;;)
        {
            // The game is away and held: no frame is mixed until it is
            // back. The title's callback is guest code a frame, and with the
            // title held at its frame (VdSwap) it would be the run's last
            // work (away::WaitWhilePaused). The frames due meanwhile are not
            // owed: the clock catches up below, as after a stopped process.
            // Kept for the others, the title goes on and so does its mixer,
            // unheard (SubmitFrame; away::MixerWaitWhilePaused says why).
            away::MixerWaitWhilePaused();
            uint32_t callback = 0, context = 0;
            {
                std::unique_lock<std::mutex> guard(g_lock);
                Client* pick = nullptr;
                for (auto& c : g_clients)
                    if (c.inUse && (!pick || c.next < pick->next)) pick = &c;
                if (!pick)
                {
                    g_wake.wait(guard);
                    continue;
                }
                const auto now = Clock::now();
                Clock::time_point due = pick->next;
                // Behind by a lot (the process was stopped): resynchronise rather
                // than pump a burst.
                if (due + 40 * kFrameInterval < now) due = now;
                const bool starving = QueuedFrames() < kLowWaterFrames && g_outputOpen &&
                                      now - lastPump >= std::chrono::milliseconds(1);
                if (due > now && !starving)
                {
                    g_wake.wait_until(guard, due);
                    continue;
                }
                if (starving && due > now) g_earlyPumps++;
                pick->next = std::max(due, now - kFrameInterval) + kFrameInterval;
                callback = pick->callback;
                context = pick->context;
            }
            lastPump = Clock::now();
            g_callbacks++;
            // The callback takes the context it registered: the title's own object.
            caller.Call(callback, context);
        }
    }

    void EnsureWorker()
    {
        if (g_workerStarted) return;
        g_workerStarted = true;
        // The mixer callback is guest code and runs on this thread, so the
        // thread needs a host stack the guest's frames fit in (platform.h).
        if (!platform::StartThread([](void*) { WorkerMain(); }, nullptr,
                                   8u * 1024u * 1024u, "audio mixer"))
        {
            LOGE("audio: the mixer thread could not be started");
            g_workerStarted = false;
        }
    }
}

uint32_t apu::audio::RegisterClient(uint32_t callback, uint32_t callbackContext)
{
    std::lock_guard<std::mutex> guard(g_lock);
    for (uint32_t i = 0; i < kMaxClients; i++)
    {
        Client& c = g_clients[i];
        if (c.inUse) continue;
        c.callback = callback;
        c.context = callbackContext;
// Black Ops' XAudio2 (XDK 11626) does the same: its callback is that
// load and a branch, and the context is the object (docs/BO1-BRINGUP.md, Sound).
        // The first callback only once the registering call has returned and
        // the title has finished setting its object up.
        c.next = Clock::now() + std::chrono::milliseconds(100);
        c.inUse = true;
        EnsureWorker();
        g_wake.notify_all();
        LOGK("audio: client %u registered, callback %08X context %08X", i, callback, callbackContext);
        return kHandleTag | i;
    }
    LOGW("audio: no free client slot");
    return 0;
}

void apu::audio::UnregisterClient(uint32_t handle)
{
    const uint32_t i = handle & 0xFFFF;
    if ((handle & 0xFFFF0000u) != kHandleTag || i >= kMaxClients) return;
    std::lock_guard<std::mutex> guard(g_lock);
    Client& c = g_clients[i];
    if (!c.inUse) return;
    c = Client{};
    LOGK("audio: client %u unregistered", i);
}

void apu::audio::SubmitFrame(uint32_t handle, uint32_t samplesGuestAddress)
{
    const uint32_t i = handle & 0xFFFF;
    if ((handle & 0xFFFF0000u) != kHandleTag || i >= kMaxClients || !samplesGuestAddress) return;
    g_frames++;
    Dump(samplesGuestAddress);
    // The game is away and kept going: nobody hears it. The sink's stream is
    // paused (android::audio::SetPaused), so the frame would sit in its ring
    // until the ring is full; it is dropped here, and the mixer's frame was
    // mixed for the title's state alone (WorkerMain).
    if (away::Paused()) { g_dropped++; return; }
    if (movies::On())
    {
        double queuedMs = QueuedFrames() * (kSamplesPerChannel * 1000.0 / kFrequency), deviceMs = -1.0;
        uint64_t underruns = 0;
#if defined(MW2_PS5)
        underruns = ps5::audio::Underruns();
#endif
        movies::Sound(queuedMs, deviceMs, underruns);
    }
#ifdef MW2_PS5
#ifdef MW2_PS5
    if (!g_outputOpen) return;
    if (QueuedFrames() > kHighWaterFrames) { g_dropped++; return; }
#else
    std::lock_guard<std::mutex> guard(g_streamLock);
    if (!g_stream) return;
    const int queued = SDL_GetAudioStreamQueued(g_stream);
    if (queued > int(kHighWaterFrames * kFrameBytes)) { g_dropped++; return; }
#endif

    // Six planes of 256 big-endian floats to interleaved host floats.
    const uint32_t* in = reinterpret_cast<const uint32_t*>(guest::Base() + samplesGuestAddress);
    alignas(16) float out[kFrameFloats];
    for (uint32_t s = 0; s < kSamplesPerChannel; s++)
        for (uint32_t c = 0; c < kChannels; c++)
        {
            uint32_t bits; std::memcpy(&bits, &in[c * kSamplesPerChannel + s], 4);
            bits = __builtin_bswap32(bits);
            std::memcpy(&out[s * kChannels + c], &bits, 4);
        }
    // The other players' voices are no part of the title's mix: the console
    // sent them to the headset (kernel/voice.cpp). Into the first client's
    // frames only, or two clients would play them twice.
    if (i == 0) kernel::voice::Mix(out, kSamplesPerChannel, kChannels);
#ifdef MW2_PS5
    ps5::audio::Write(out, kSamplesPerChannel);
#else
    if (!SDL_PutAudioStreamData(g_stream, out, int(kFrameBytes)))
    {
        static bool warned = false;
        if (!warned) { warned = true; LOGW("audio: put failed (%s)", SDL_GetError()); }
    }
#endif
#endif
}

void apu::audio::Report()
{
    if (!g_callbacks) return;
    LOGI("audio: %llu callbacks, %llu frames submitted, %llu dropped, %llu early pumps; output %s",
         (unsigned long long)g_callbacks.load(), (unsigned long long)g_frames.load(),
         (unsigned long long)g_dropped.load(), (unsigned long long)g_earlyPumps.load(),
         g_outputOpen ? "open" : "closed");
}
