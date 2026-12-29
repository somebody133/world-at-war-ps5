#pragma once
// The keyboard the console's system draws when a title asks for text
// (XamShowKeyboardUI): a class's name, a clan tag. Letters are chosen with the
// d-pad or the left stick. The debug menu asks for the player's name with it.
#ifdef MW2_PS5
#include "../screen.h"

#include <cstdint>
#include <functional>
#include <string>

namespace ps5::keyboard
{
    struct Ask
    {
        uint32_t user = 0;          // whose controller types
        std::string title, text;    // the heading, and what is there to begin with
        size_t most = 0;            // letters
        bool capital = true;        // an empty text starts with one
        // On the thread that read the last press: whether the player was done
        // with the text or left it, and the text.
        std::function<void(bool done, const std::string& text)> answer;
    };
    // False when another screen is open; `answer` is then never called.
    bool Open(Ask ask);
    // As ps5::menu's.
    bool Input(uint32_t user, uint16_t buttons);
    bool Picture(uint32_t windowHeight, screen::Image& image);
}
#endif  // MW2_PS5
