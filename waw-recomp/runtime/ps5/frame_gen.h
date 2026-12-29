#pragma once
// Frame generation as the player sees it: what is chosen in the debug menu,
// whether it can run and why not, and when the made frames are left out for a
// while. The frames themselves are made in gpu/vulkan/frame_maker.cpp and
// shown between the title's by the presenter, on a 120 Hz output.
#ifdef MW2_PS5
#include <cstdint>
#include <string>

namespace ps5::frame_gen
{
    // MW2_FRAME_GEN: "amd" or "lossless", anything else is off.
    enum class Maker : uint8_t { Off, Amd, Lossless };
    Maker Asked();                          // this run's
    const char* Value(Maker maker);         // as the settings file has it
    const char* Name(Maker maker);          // as the menu has it

    // Where the player's own Lossless.dll goes, and whether there is one.
    constexpr const char* kLosslessFolder = "/app0/lossless";
    bool HasLossless();

    // Whether this run asks for a 120 Hz output: a maker is chosen and has
    // what it needs.
    bool WantsFastOutput();

    // How it stands, for the menu's page.
    enum class State : uint8_t { Off, Starting, Running, Resting, NoFastScreen, NoDll, BadDll, Failed };
    State Now();
    void Set(State state);

    // When made frames are left out: two seconds in a row with fewer than 57
    // of the title's frames in each stop them for ten seconds, and for twice
    // as long each time it happens again soon, a minute at most. No clock of
    // its own, for the test.
    class Pace
    {
    public:
        // One of the title's frames, `ms` after the one before. Whether a
        // frame is to be made before it.
        bool Frame(double ms);

    private:
        static constexpr double kEnough = 57, kShortest = 10'000, kLongest = 60'000;
        double secondMs_ = 0, restMs_ = 0, nextRestMs_ = kShortest, goodMs_ = 0;
        uint32_t frames_ = 0, slow_ = 0;
    };
}
#endif  // MW2_PS5
