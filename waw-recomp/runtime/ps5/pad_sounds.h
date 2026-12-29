#pragma once
// Some of the title's own sounds from the controller, or a headset plugged
// into it, and not the television: a headshot's and the announcer's lines when
// a kill streak is called in, in the multiplayer. MW2_PAD_SOUNDS=0 leaves them where they were.
//
// The decoder (apu/xma.cpp) hands over what it decodes of such a sound and
// gives the title silence for it. Voice chat's output thread (voice.cpp) plays
// it with the other players. Where the controller takes no sound the main
// output does, so that none is lost.
#ifdef MW2_PS5
#include <atomic>
#include <cstdint>
#include <chrono>

namespace ps5::pad_sounds
{
    bool On();

    // Where a sound is heard. One that waits is held back until that is known,
    // or for kWaits at most, and is then the television's; nothing of it is lost.
    enum class At : uint8_t { Waits, Controller, Television };
    using Place = std::atomic<At>;
    constexpr auto kWaits = std::chrono::milliseconds(100);

    // From the decoder: `frames` more of the sound on decoder context
    // `source`, interleaved 16-bit big-endian. Never waits for a device.
    // Without a `place` it is the controller's.
    void Take(uint32_t source, const uint8_t* samples, uint32_t frames, uint32_t channels, uint32_t rate, float gain,
              Place* place = nullptr);
    // The sound on `source` has no more to come; what is here is played out.
    void End(uint32_t source);

    // Adds what is to be heard now, mono at 48 kHz, in the room `samples`
    // leaves. False for nothing. Each output has its own; the television's has
    // all while the controller takes no sound.
    enum class Of : uint8_t { Controller, Television, All };
    bool Mix(float* samples, uint32_t frames, Of output);
}
#endif
