#pragma once
// The frame rate of a run, kept so that one build can be compared with the
// next, where waw-settings.txt has MW2_FPS_LOG=1: /app0/waw-fps.txt grows a line for each ten seconds of a scene and one
// for the whole of it, with the build and the resolution in each. A scene is
// the level whose fastfile was opened last; a line is about frames the title
// finished and the display was given, not the display's own blanks.
#ifdef MW2_PS5
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace ps5::frames
{
    using Clock = std::chrono::steady_clock;

    // Counts a stretch of frames. No clock and no file of its own, for the test.
    class Tally
    {
    public:
        explicit Tally(double hz) : blankMs_(1000.0 / (hz > 0 ? hz : 59.94)) {}
        void Frame(double ms);
        uint32_t Frames() const { return frames_; }
        double Seconds() const { return totalMs_ / 1000; }
        // "average 59.9, lowest second 58, longest frame 17.1 ms, 2 late of 599"
        std::string Text() const;

    private:
        double blankMs_;
        double totalMs_ = 0, longestMs_ = 0, secondMs_ = 0;
        uint32_t frames_ = 0, late_ = 0, secondFrames_ = 0;
        double lowest_ = -1;   // the fewest a second of any whole second
    };

    // The graphics chip's work a frame. No clock of its own either.
    class Work
    {
    public:
        void Frame(double ms);
        void Add(const Work& more);
        uint32_t Frames() const { return frames_; }
        // "GPU average 6.1 ms, highest 9.0, 12.5% of 600 over 8.3"
        std::string Text() const;

    private:
        // Half a 60 Hz frame: what is left for a second picture beside it.
        static constexpr double kHalf = 1000.0 / 119.88;
        double totalMs_ = 0, highestMs_ = 0;
        uint32_t frames_ = 0, over_ = 0;
    };

    // The level a fastfile belongs to: "menu" for the menus', "" for one that
    // is loaded beside a level and says nothing of where the title is.
    std::string SceneOf(std::string_view file);

    // MW2_FPS_LOG: without it none of what follows does anything.
    bool On();

    // The title opened this file; any thread.
    void Opened(std::string_view file);
    // The chip was at work this long on a frame, some frames ago; any thread.
    void Worked(double ms);
    // And this long on a frame between two of them (frame_gen.h).
    void Made(double ms);
    // The presenter's thread: a frame of the title's goes to the display.
    void Shown(uint32_t width, uint32_t height, Clock::time_point now = Clock::now());
}
#endif  // MW2_PS5
