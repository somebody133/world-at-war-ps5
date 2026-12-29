#pragma once
// The PlayStation's buttons where the title draws the Xbox's.
//
// The title writes a button in a line of text as a character of its font: 1 is
// A, 2 is B and so on, each with a cell in the one picture all the fonts share
// (512x1024, gamefonts_xenon). That picture is redrawn here as it is uploaded:
// the letters stay the title's and the buttons' cells are drawn over with
// shapes made by this file, so nothing of the game's is stored or shipped.
// Three pictures of ui.ff are redrawn whole: the controller of the options'
// layouts, the lines from its controls to their names, and a small A.
// MW2_XBOX_BUTTONS=1 leaves the title's own.
#ifdef MW2_PS5
#include <cstdint>
#include <vector>

namespace ps5::buttons
{
    enum class Picture { None, Font, Controller, Lines, Button };

    // Whether this run draws them at all.
    bool On();
    // Whether a texture of this size may be one of them, before it is decoded:
    // `block` is the first of a DXT4_5 texture, which is clear in all of them.
    bool MayBe(uint32_t width, uint32_t height, const uint8_t* block);
    // Which of them an RGBA picture is, by where it is opaque and of what
    // colour: a texture has no name by the time it is uploaded.
    Picture Which(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height);
    // The picture to upload in its place, some times larger each way, as the
    // frame is; `width` and `height` become its own.
    std::vector<uint8_t> Redraw(Picture picture, const std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height);
}
#endif  // MW2_PS5
