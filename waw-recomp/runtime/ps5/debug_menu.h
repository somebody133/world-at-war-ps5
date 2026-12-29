#pragma once
// The debug menu of a PlayStation 5 title: Options and the touch pad pressed
// together open it over the game and shut it again. It switches the frame
// counter on and off, which shows at once, and chooses the resolution, which
// the next start draws at (every shader is made for one scale), and whom
// that start plays with. What is chosen is kept in the title's settings file (process.cpp).
#ifdef MW2_PS5
#include "../screen.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace ps5::menu
{
    // What a controller holds, at every read of it, as guide::Input takes it:
    // signin::kGuide is the two buttons together. True when the title is not
    // to see it.
    bool Input(uint32_t user, uint16_t buttons);

    // The menu, for a window of this height. False while it is shut.
    bool Picture(uint32_t windowHeight, screen::Image& image);

    // The presenter's, on its thread alone: a frame of the title's goes to the
    // display now.
    void FrameShown(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    // A picture that was not on the screen before goes to it: one of the
    // title's, or one made between two of them (frame_gen.h).
    void PictureShown();
    // The frame counter's picture for a window of this height, null while it
    // is off. The picture is rewritten twice a second, when `version` moves.
    const screen::Image* Counter(uint32_t windowHeight,
                                 std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    // At the start, with the settings file read: which resolution this run
    // draws at. One newly chosen is on trial. It is asked about once the title
    // is up, and a start after one that never had a yes -- it stopped, it was
    // black, nobody answered -- draws at the last that did.
    void SettleResolution();

    // The settings file's text with `name` given `value`, or taken out when
    // `value` is empty; every other line as it was.
    std::string WithSetting(const std::string& text, const std::string& name, const std::string& value);
}
#endif  // MW2_PS5
