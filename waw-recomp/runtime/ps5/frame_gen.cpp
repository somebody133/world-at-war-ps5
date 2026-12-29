// Frame generation's setting, state and pace (frame_gen.h).
#ifdef MW2_PS5
#include "frame_gen.h"
#include "../env.h"

#include <algorithm>
#include <atomic>
#include <dirent.h>
#include <strings.h>

namespace
{
    std::atomic<ps5::frame_gen::State> g_state{ ps5::frame_gen::State::Off };
}

ps5::frame_gen::Maker ps5::frame_gen::Asked()
{
    static const Maker asked = [] {
        const char* value = env::Text("MW2_FRAME_GEN");
        for (const Maker maker : { Maker::Amd, Maker::Lossless })
            if (value && std::string(value) == Value(maker)) return maker;
        return Maker::Off;
    }();
    return asked;
}

const char* ps5::frame_gen::Value(Maker maker)
{
    return maker == Maker::Amd ? "amd" : maker == Maker::Lossless ? "lossless" : "";
}

const char* ps5::frame_gen::Name(Maker maker)
{
    return maker == Maker::Amd ? "AMD" : maker == Maker::Lossless ? "Lossless Scaling" : "Off";
}

bool ps5::frame_gen::HasLossless()
{
    DIR* folder = opendir(kLosslessFolder);
    if (!folder) return false;
    bool found = false;
    while (const dirent* entry = readdir(folder)) found = found || !strcasecmp(entry->d_name, "Lossless.dll");
    closedir(folder);
    return found;
}

bool ps5::frame_gen::WantsFastOutput()
{
    return Asked() != Maker::Off && (Asked() != Maker::Lossless || HasLossless());
}

ps5::frame_gen::State ps5::frame_gen::Now() { return g_state.load(std::memory_order_relaxed); }
void ps5::frame_gen::Set(State state) { g_state.store(state, std::memory_order_relaxed); }

bool ps5::frame_gen::Pace::Frame(double ms)
{
    // A load or a held game says nothing of how fast the title is.
    if (ms > 1000)
    {
        secondMs_ = 0;
        frames_ = slow_ = 0;
        return restMs_ <= 0;
    }
    if (restMs_ > 0 && (restMs_ -= ms) <= 0)
    {
        restMs_ = secondMs_ = goodMs_ = 0;
        frames_ = slow_ = 0;
    }
    if (restMs_ > 0) return false;
    secondMs_ += ms;
    frames_++;
    if (secondMs_ < 1000) return true;
    const bool slow = 1000.0 * frames_ / secondMs_ < kEnough;
    slow_ = slow ? slow_ + 1 : 0;
    goodMs_ = slow ? 0 : goodMs_ + secondMs_;
    secondMs_ = 0;
    frames_ = 0;
    if (goodMs_ >= 30'000) nextRestMs_ = kShortest;
    if (slow_ < 2) return true;
    slow_ = 0;
    restMs_ = nextRestMs_;
    nextRestMs_ = std::min(2 * nextRestMs_, kLongest);
    return false;
}
#endif  // MW2_PS5
