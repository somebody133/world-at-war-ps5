// The title's sounds that go to the controller (pad_sounds.h).
#ifdef MW2_PS5
#include "pad_sounds.h"
#include "../env.h"

#include <algorithm>
#include <mutex>
#include <vector>

namespace
{
    constexpr uint32_t kOut = 48000;
    constexpr size_t kStart = kOut / 100;           // held back at first, for a decoder that comes late
    constexpr size_t kMost = kOut * 2;              // of one sound; its ring is far shorter
    constexpr uint32_t kPatience = 4;               // blocks a sound shorter than kStart waits
    constexpr float kLoudest = 0.95f;

    struct Sound
    {
        uint32_t source = 0;
        std::vector<float> samples;                 // at 48 kHz
        size_t at = 0;
        double step = 0;                            // where the next sample lies past the last one taken
        float last = 0;
        uint32_t waited = 0;
        bool ended = false, began = false;
        ps5::pad_sounds::Place* place = nullptr;    // null: the controller
        std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();
    };

    std::mutex g_lock;
    std::vector<Sound> g_sounds;

    ps5::pad_sounds::At Where(const Sound& sound)
    {
        using ps5::pad_sounds::At;
        if (!sound.place) return At::Controller;
        At at = sound.place->load();
        if (at == At::Waits && std::chrono::steady_clock::now() - sound.since >= ps5::pad_sounds::kWaits
            && sound.place->compare_exchange_strong(at, At::Television))
            at = At::Television;
        return at;
    }
}

bool ps5::pad_sounds::On()
{
#ifdef WAW_TITLE_MP
    static const bool on = env::Number("MW2_PAD_SOUNDS", 1) != 0;
    return on;
#else
    return false;
#endif
}

void ps5::pad_sounds::Take(uint32_t source, const uint8_t* samples, uint32_t frames, uint32_t channels, uint32_t rate, float gain, Place* place)
{
    if (!frames || !channels || !rate) return;
    std::lock_guard lock(g_lock);
    auto sound = std::find_if(g_sounds.begin(), g_sounds.end(), [&](const Sound& s) { return s.source == source && !s.ended; });
    if (sound == g_sounds.end())
    {
        g_sounds.emplace_back();
        sound = g_sounds.end() - 1;
        sound->source = source;
        sound->place = place;
    }
    const double pace = double(rate) / kOut;
    for (uint32_t i = 0; i < frames; i++)
    {
        float sum = 0;
        for (uint32_t c = 0; c < channels; c++, samples += 2) sum += float(int16_t(samples[0] << 8 | samples[1]));
        const float next = sum * gain / (32768.0f * float(channels));
        for (; sound->step < 1; sound->step += pace)
            if (sound->samples.size() < kMost) sound->samples.push_back(sound->last + (next - sound->last) * float(sound->step));
        sound->step -= 1;
        sound->last = next;
    }
}

void ps5::pad_sounds::End(uint32_t source)
{
    std::lock_guard lock(g_lock);
    for (Sound& sound : g_sounds)
        if (sound.source == source) sound.ended = true;
}

bool ps5::pad_sounds::Mix(float* samples, uint32_t frames, Of output)
{
    std::lock_guard lock(g_lock);
    if (g_sounds.empty()) return false;
    std::vector<float> sum(frames);
    bool any = false;
    for (Sound& sound : g_sounds)
    {
        const At at = Where(sound);
        if (at == At::Waits || (output != Of::All && (at == At::Television) != (output == Of::Television))) continue;
        if (!sound.began && !sound.ended && sound.samples.size() < kStart && sound.waited++ < kPatience) continue;
        sound.began = true;
        const size_t count = std::min<size_t>(frames, sound.samples.size() - sound.at);
        for (size_t i = 0; i < count; i++) sum[i] += sound.samples[sound.at + i];
        sound.at += count;
        any = any || count;
        if (sound.at == sound.samples.size()) { sound.samples.clear(); sound.at = 0; }
        else if (sound.at >= kOut / 4) { sound.samples.erase(sound.samples.begin(), sound.samples.begin() + long(sound.at)); sound.at = 0; }
    }
    std::erase_if(g_sounds, [](const Sound& s) { return s.ended && s.samples.empty(); });
    if (any)
        for (uint32_t i = 0; i < frames; i++)
            // The players' voices keep their own level: these give way.
            if (sum[i] != 0) samples[i] = std::clamp(samples[i] + sum[i], std::min(-kLoudest, samples[i]), std::max(kLoudest, samples[i]));
    return any;
}
#endif  // MW2_PS5
