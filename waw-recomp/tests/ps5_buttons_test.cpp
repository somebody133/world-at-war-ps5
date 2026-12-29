// The PlayStation's buttons in the font's picture (runtime/ps5/buttons.h), over
// a made-up picture with the font's cells. An argument names a folder to
// write the redrawn pictures to, as PAMs, to look at.
#include "runtime/ps5/buttons.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <string>

using namespace ps5::buttons;

namespace
{
    struct Image
    {
        uint32_t width, height;
        std::vector<uint8_t> rgba = std::vector<uint8_t>(size_t(width) * height * 4);
        uint8_t* At(uint32_t x, uint32_t y) { return rgba.data() + (size_t(y) * width + x) * 4; }
        void Fill(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255)
        {
            for (uint32_t y = y0; y <= y1; y++)
                for (uint32_t x = x0; x <= x1; x++) { uint8_t* t = At(x, y); t[0] = r; t[1] = g; t[2] = b; t[3] = a; }
        }
        Picture Is() const { return Which(rgba, width, height); }
        Image Redrawn() const
        {
            Image out{ width, height };
            out.rgba = Redraw(Is(), rgba, out.width, out.height);
            assert(out.rgba.size() == size_t(out.width) * out.height * 4);
            return out;
        }
        void Write(const std::string& path) const
        {
            std::FILE* file = std::fopen(path.c_str(), "wb");
            std::fprintf(file, "P7\nWIDTH %u\nHEIGHT %u\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", width, height);
            std::fwrite(rgba.data(), 1, rgba.size(), file);
            std::fclose(file);
        }
    };
}

int main(int argc, char** argv)
{
    const std::string folder = argc > 1 ? argv[1] : "";

    Image font{ 512, 1024 };
    assert(font.Is() == Picture::None && Which({}, 512, 1024) == Picture::None);
    font.Fill(0, 0, 511, 1023, 255, 255, 255);         // opaque throughout is some other picture
    assert(font.Is() == Picture::None);
    // Rows of cells, clear between the large ones, and a letter.
    font.Fill(0, 0, 511, 1023, 0, 0, 0, 0);
    font.Fill(86, 147, 392, 189, 255, 255, 255);
    for (uint32_t x : { 129u, 175u, 221u }) font.Fill(x, 147, x + 2, 189, 0, 0, 0, 0);
    font.Fill(0, 221, 511, 318, 255, 255, 255);
    font.Fill(10, 400, 20, 410, 255, 255, 255);
    assert(font.Is() == Picture::Font);
    Image out = font.Redrawn();
    assert(out.width == 1536);
    // The letter is where it was, and so is the clear picture around it.
    assert(out.At(15 * 3, 405 * 3)[3] == 255 && out.At(30 * 3, 405 * 3)[3] == 0);
    // Cross: blue in the middle, clear at the cell's corner, and the cell's
    // neighbour is untouched.
    const uint8_t* cross = out.At(107 * 3 + 1, 168 * 3 + 1);
    assert(cross[3] == 255 && cross[2] > 200 && cross[2] > cross[0] + 60);
    assert(out.At(86 * 3, 147 * 3)[3] == 0);
    assert(out.At(373 * 3 + 1, 237 * 3)[3] == 255);
    // Circle: hollow, and red on its ring.
    assert(out.At(153 * 3 + 1, 168 * 3 + 1)[0] < 60);
    const uint8_t* ring = out.At(uint32_t(153.5f * 3 + .47f * 63), 168 * 3 + 1);
    assert(ring[0] > 200 && ring[1] < 140);

    // The controller, by its four colours; without one of them it is another.
    Image pad{ 512, 512 };
    pad.Fill(50, 132, 458, 407, 230, 230, 230);
    pad.Fill(365, 183, 391, 207, 220, 200, 40);
    pad.Fill(333, 215, 357, 239, 50, 90, 220);
    pad.Fill(398, 214, 422, 238, 210, 40, 40);
    assert(pad.Is() == Picture::None);
    pad.Fill(365, 246, 389, 270, 60, 180, 60);
    assert(pad.Is() == Picture::Controller);
    if (!folder.empty()) { out.Write(folder + "/font.pam"); pad.Redrawn().Write(folder + "/controller.pam"); }

    // The lines to its controls.
    Image lines{ 512, 512 };
    const auto line = [&](uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) { lines.Fill(x0, y0, x1, y1, 255, 255, 255); };
    line(98, 130, 146, 131); line(55, 232, 134, 233); line(213, 75, 214, 212); line(299, 123, 300, 212);
    line(364, 130, 414, 131); line(194, 303, 195, 397); line(313, 304, 314, 369);
    assert(lines.Is() == Picture::Lines);
    Image ways = lines.Redrawn();
    assert(ways.At(214 * 2, 100 * 2)[3] > 200 && ways.At(110 * 2, 233 * 2)[3] == 0);
    if (!folder.empty()) ways.Write(folder + "/lines.pam");
    line(60, 60, 200, 300);     // more than lines
    assert(lines.Is() == Picture::None);

    // The small A.
    Image small{ 32, 32 };
    small.Fill(3, 5, 28, 26, 40, 170, 40);
    assert(small.Is() == Picture::None);
    small.Fill(13, 10, 19, 22, 240, 240, 240);
    assert(small.Is() == Picture::Button);
    assert(small.Redrawn().At(64, 64)[2] > 200);

    // A DXT4_5 block's first texel, clear or not.
    const uint8_t none[8] = {}, full[8] = { 255, 255 }, low[8] = { 255, 0, 1 }, zero[8] = { 0, 255, 6 }, most[8] = { 0, 255, 7 };
    assert(MayBe(512, 512, none) && !MayBe(512, 512, full) && MayBe(32, 32, low) && MayBe(32, 32, zero) && !MayBe(32, 32, most));
    assert(!MayBe(256, 256, none) && MayBe(512, 1024, full));
    std::printf("ps5_buttons_test: all good\n");
}
