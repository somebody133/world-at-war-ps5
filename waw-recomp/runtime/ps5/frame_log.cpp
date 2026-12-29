// The frame rate of every run (frame_log.h).
#ifdef MW2_PS5
#include "frame_log.h"
#include "../env.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <thread>
#include <utility>

// The build kit's version (cmake/ps5.cmake).
#ifndef MW2_PS5_BUILD
#define MW2_PS5_BUILD "unnamed"
#endif

namespace
{
    constexpr const char* kFile = "/app0/waw-fps.txt";
    constexpr double kStretchSeconds = 10;
    // A longer gap is a load or a held game, not a slow frame: it ends the
    // stretch and is said by itself.
    constexpr double kGapMs = 1000;

    std::mutex g_lock;
    std::string g_opened = "start";
    std::atomic<uint32_t> g_changes{ 0 };
    ps5::frames::Work g_work, g_made;   // since they were last taken, under the lock

    // On a thread of its own: the presenter's next frame does not wait for a
    // file.
    void Write(std::string line)
    {
        std::thread([line = std::move(line)] {
            static std::mutex turn;
            std::lock_guard lock(turn);
            std::FILE* file = std::fopen(kFile, "a");
            if (!file) return;
            char day[32] = "";
            const std::time_t now = std::time(nullptr);
            std::tm utc{};
            if (gmtime_r(&now, &utc)) std::strftime(day, sizeof day, "%Y-%m-%d %H:%M:%S", &utc);
            std::fprintf(file, "%s UTC | build %s | %s\n", day, MW2_PS5_BUILD, line.c_str());
            std::fclose(file);
        }).detach();
    }
}

void ps5::frames::Tally::Frame(double ms)
{
    frames_++;
    totalMs_ += ms;
    longestMs_ = std::max(longestMs_, ms);
    if (ms > 1.5 * blankMs_) late_++;
    secondFrames_++;
    secondMs_ += ms;
    if (secondMs_ >= 1000)
    {
        const double rate = 1000.0 * secondFrames_ / secondMs_;
        lowest_ = lowest_ < 0 ? rate : std::min(lowest_, rate);
        secondMs_ = 0;
        secondFrames_ = 0;
    }
}

std::string ps5::frames::Tally::Text() const
{
    const double average = totalMs_ > 0 ? 1000.0 * frames_ / totalMs_ : 0;
    char text[160];
    std::snprintf(text, sizeof text, "average %.1f, lowest second %.1f, longest frame %.1f ms, %u late of %u", average,
                  lowest_ < 0 ? average : lowest_, longestMs_, late_, frames_);
    return text;
}

void ps5::frames::Work::Frame(double ms)
{
    frames_++;
    totalMs_ += ms;
    highestMs_ = std::max(highestMs_, ms);
    if (ms > kHalf) over_++;
}

void ps5::frames::Work::Add(const Work& more)
{
    frames_ += more.frames_;
    totalMs_ += more.totalMs_;
    highestMs_ = std::max(highestMs_, more.highestMs_);
    over_ += more.over_;
}

std::string ps5::frames::Work::Text() const
{
    if (!frames_) return "GPU not timed";
    char text[96];
    std::snprintf(text, sizeof text, "GPU average %.1f ms, highest %.1f, %.1f%% of %u over 8.3", totalMs_ / frames_,
                  highestMs_, 100.0 * over_ / frames_, frames_);
    return text;
}

bool ps5::frames::On()
{
    static const bool on = env::Flag("MW2_FPS_LOG");
    return on;
}

void ps5::frames::Worked(double ms)
{
    if (!On()) return;
    std::lock_guard lock(g_lock);
    g_work.Frame(ms);
}

void ps5::frames::Made(double ms)
{
    if (!On()) return;
    std::lock_guard lock(g_lock);
    g_made.Frame(ms);
}

std::string ps5::frames::SceneOf(std::string_view file)
{
    if (const size_t slash = file.find_last_of("/\\"); slash != std::string_view::npos) file.remove_prefix(slash + 1);
    std::string name(file);
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (name.size() <= 3 || name.compare(name.size() - 3, 3, ".ff") != 0) return {};
    name.resize(name.size() - 3);
    if (name == "ui" || name == "ui_mp") return "menu";
    for (const char* beside : { "code_post_gfx", "common", "localized", "patch" })
        if (name.compare(0, std::string_view(beside).size(), beside) == 0) return {};
    for (const char* end : { "_load", "_patch" })
    {
        const std::string_view tail(end);
        if (name.size() > tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0) return {};
    }
    return name;
}

void ps5::frames::Opened(std::string_view file)
{
    if (!On()) return;
    std::string scene = SceneOf(file);
    if (scene.empty()) return;
    std::lock_guard lock(g_lock);
    g_opened = std::move(scene);
    g_changes.fetch_add(1, std::memory_order_release);
}

void ps5::frames::Shown(uint32_t width, uint32_t height, Clock::time_point now)
{
    if (!On()) return;
    // The presenter's own.
    static std::string scene = "start";
    static uint32_t seen = 0;
    static Clock::time_point last{};
    static double at = 0;   // seconds of the scene behind the stretch
    static Tally stretch(0), whole(0);
    static Work wholeWork, wholeMade;
    struct Taken { Work work, made; };
    const auto takeWork = [] {
        std::lock_guard lock(g_lock);
        const Taken taken{ std::exchange(g_work, {}), std::exchange(g_made, {}) };
        wholeWork.Add(taken.work);
        wholeMade.Add(taken.made);
        return taken;
    };
    char size[32];
    std::snprintf(size, sizeof size, "%ux%u", width, height);
    auto say = [&](const char* what, const Tally& tally, const Taken& taken) {
        char head[160];
        std::snprintf(head, sizeof head, "%s | %s | %s %.0f to %.0f s | ", size, scene.c_str(), what, at,
                      at + tally.Seconds());
        Write(head + tally.Text() + " | " + taken.work.Text() +
              (taken.made.Frames() ? " | made frames: " + taken.made.Text() : ""));
    };

    const bool first = last == Clock::time_point{};
    const double ms = first ? 0 : std::chrono::duration<double, std::milli>(now - last).count();
    last = now;
    if (const uint32_t changes = g_changes.load(std::memory_order_acquire); changes != seen)
    {
        // The frame that ends the wait for a level belongs to neither side.
        takeWork();
        if (whole.Frames()) { at = 0; say("whole scene", whole, { wholeWork, wholeMade }); }
        wholeWork = wholeMade = {};
        std::lock_guard lock(g_lock);
        seen = changes;
        scene = g_opened;
        at = 0;
        stretch = whole = Tally(0);
        return;
    }
    if (first) return;
    if (ms > kGapMs)
    {
        char text[128];
        std::snprintf(text, sizeof text, "%s | %s | no frame for %.1f s", size, scene.c_str(), ms / 1000);
        Write(text);
        at += ms / 1000;
        return;
    }
    stretch.Frame(ms);
    whole.Frame(ms);
    if (stretch.Seconds() < kStretchSeconds) return;
    say("from", stretch, takeWork());
    at += stretch.Seconds();
    stretch = Tally(0);
}
#endif  // MW2_PS5
