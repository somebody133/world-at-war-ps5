#pragma once
// A friend's invitation on the screen, which the console's own system shows
// for a title that is Sony's. It says who asks in the middle of the
// picture for ten seconds, above the sights during a match, and along the top while it goes on waiting. It
// takes no button from the game; Options and the touch pad together,
// which open the debug menu (debug_menu.h) at other times, then open the
// question, and only there X accepts and O declines.
//
// An invitation to the title's other program is taken there: this one leaves
// it in the title's folder and starts the other in its place.
#ifdef MW2_PS5
#include "../screen.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace online { struct Invite; }

namespace ps5::invite
{
    // One that was accepted in the title's other program, once the service is
    // up (or is not).
    void Begin();

    // What a controller holds, as ps5::menu::Input takes it. True when the
    // title is not to see it.
    bool Input(uint32_t user, uint16_t buttons);
    // The question, for a window of this height. False while it is shut.
    bool Picture(uint32_t windowHeight, screen::Image& image);
    // Who asks, while he waits for an answer and nothing else is open; null
    // when nobody does. The presenter's, on its thread alone.
    const screen::Image* Banner(uint32_t windowHeight, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    // Where the last one's upper edge goes, `height` pixels tall: the middle
    // of the window, a quarter of the way down while a match is played, or the top.
    int32_t Top(uint32_t windowHeight, uint32_t height, bool plays);
    bool Plays();

    // One as the file between the programs has it, and back. False for a text
    // that is no such thing, or older than what started this program.
    std::string Written(const online::Invite& invite, int64_t now);
    bool Read(const std::string& text, int64_t now, online::Invite& invite);
}
#endif  // MW2_PS5
