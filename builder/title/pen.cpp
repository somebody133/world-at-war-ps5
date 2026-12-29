#include "pen.h"
#include "fonts.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "../vendor/stb_truetype.h"
#pragma clang diagnostic pop

namespace
{
    constexpr int kHeight = 2160;

    struct Font
    {
        stbtt_fontinfo info{};
        float capital = 1;      // the height of an H, in the font's units
        explicit Font(const unsigned char* data)
        {
            stbtt_InitFont(&info, data, 0);
            int x0, y0, x1, y1;
            stbtt_GetCodepointBox(&info, 'H', &x0, &y0, &x1, &y1);
            capital = float(y1);
        }
    };
    const Font& Face(bool bold)
    {
        static const Font regular(kRegular), heavy(kBold);
        return bold ? heavy : regular;
    }
    int Letter(char c) { return c >= 0x20 && c < 0x7F ? c : '?'; }

    void Blend(Canvas& canvas, int x, int y, Colour colour, unsigned cover)
    {
        if (!cover || x < 0 || y < 0 || x >= canvas.width || y >= canvas.height) return;
        uint32_t& pixel = canvas.pixels[size_t(y) * canvas.width + x];
        uint32_t mixed = 0xFF;
        for (const int shift : { 16, 8, 0 })
            mixed = mixed << 8 | ((colour >> shift & 0xFF) * cover + (pixel >> shift & 0xFF) * (255 - cover) + 127) / 255;
        pixel = mixed;
    }

    // `distance` is how far a point is inside the shape, in the canvas's pixels.
    void Fill(Canvas& canvas, float x, float y, float w, float h, Colour colour, const auto& distance)
    {
        for (int row = int(y) - 1; row <= int(y + h) + 1; row++)
            for (int column = int(x) - 1; column <= int(x + w) + 1; column++)
                Blend(canvas, column, row, colour, unsigned(std::clamp(distance(column + 0.5f - x, row + 0.5f - y) + 0.5f, 0.0f, 1.0f) * 255));
    }

    struct Glyph { int x = 0, y = 0, w = 0, h = 0; std::vector<unsigned char> cover; };

    void DrawText(Canvas& canvas, const Font& font, bool bold, float scale, float x, int baseline, const std::string& text, Colour colour)
    {
        static std::map<std::tuple<bool, float, int, int>, Glyph> made;     // the last is the quarter of a pixel it starts at
        for (size_t i = 0; i < text.size(); i++)
        {
            const int letter = Letter(text[i]), whole = int(std::floor(x)), quarter = int((x - whole) * 4);
            const auto [at, fresh] = made.try_emplace({ bold, scale, letter, quarter });
            Glyph& glyph = at->second;
            if (fresh)
            {
                int x1, y1;
                stbtt_GetCodepointBitmapBoxSubpixel(&font.info, letter, scale, scale, quarter / 4.0f, 0, &glyph.x, &glyph.y, &x1, &y1);
                glyph.w = x1 - glyph.x, glyph.h = y1 - glyph.y;
                glyph.cover.resize(size_t(glyph.w) * glyph.h);
                if (!glyph.cover.empty())
                    stbtt_MakeCodepointBitmapSubpixel(&font.info, glyph.cover.data(), glyph.w, glyph.h, glyph.w, scale, scale, quarter / 4.0f, 0, letter);
            }
            for (int row = 0; row < glyph.h; row++)
                for (int column = 0; column < glyph.w; column++)
                    Blend(canvas, whole + glyph.x + column, baseline + glyph.y + row, colour, glyph.cover[size_t(row) * glyph.w + column]);
            int advance, bearing;
            stbtt_GetCodepointHMetrics(&font.info, letter, &advance, &bearing);
            if (i + 1 < text.size()) advance += stbtt_GetCodepointKernAdvance(&font.info, letter, Letter(text[i + 1]));
            x += advance * scale;
        }
    }
}

int Pen::Width(int capital, const std::string& text, bool bold)
{
    const Font& font = Face(bold);
    long units = 0;
    for (size_t i = 0; i < text.size(); i++)
    {
        int advance, bearing;
        stbtt_GetCodepointHMetrics(&font.info, Letter(text[i]), &advance, &bearing);
        units += advance;
        if (i + 1 < text.size()) units += stbtt_GetCodepointKernAdvance(&font.info, Letter(text[i]), Letter(text[i + 1]));
    }
    return int(std::ceil(units * (capital / font.capital)));
}

void Pen::Draw(Canvas& canvas) const
{
    canvas.pixels.resize(size_t(canvas.width) * canvas.height);
    const float by = float(canvas.height) / kHeight;
    for (const Item& item : items)
    {
        const float x = item.x * by, y = item.y * by, w = item.w * by, h = item.h * by, thick = item.thick * by;
        switch (item.kind)
        {
        case Kind::Box:
        {
            const int left = std::clamp(int(std::lround(x)), 0, canvas.width), right = std::clamp(int(std::lround(x + w)), 0, canvas.width);
            const int top = std::clamp(int(std::lround(y)), 0, canvas.height), bottom = std::clamp(int(std::lround(y + h)), 0, canvas.height);
            for (int row = top; row < bottom; row++)
                std::fill_n(canvas.pixels.begin() + long(row) * canvas.width + left, std::max(right - left, 0), 0xFF000000u | item.colour);
            break;
        }
        case Kind::Pill:
            Fill(canvas, x, y, w, h, item.colour, [&](float px, float py) {
                const float r = h / 2, nearest = std::clamp(px, r, w - r);
                const float inside = r - std::hypot(px - nearest, py - r);
                return std::min(inside, thick - inside);
            });
            break;
        case Kind::Strokes:
            Fill(canvas, x, y, w, h, item.colour, [&](float px, float py) {
                const float off = std::min(std::fabs(px - py), std::fabs(px + py - w)) * 0.70710678f;
                return std::min(thick / 2 - off, std::min(std::min(px, py), std::min(w - px, h - py)));
            });
            break;
        case Kind::Round:
            Fill(canvas, x, y, w, h, item.colour, [&](float px, float py) {
                const float ox = std::fabs(px - w / 2) - (w / 2 - thick), oy = std::fabs(py - h / 2) - (h / 2 - thick);
                return thick - std::hypot(std::max(ox, 0.0f), std::max(oy, 0.0f)) - std::min(std::max(ox, oy), 0.0f);
            });
            break;
        case Kind::Triangle:
            Fill(canvas, x, y, w, h, item.colour, [&](float px, float py) {
                // How far inside the nearest side: the base, or the one of the two others on this half.
                const float side = (py * (w / 2) - std::fabs(px - w / 2) * h) / std::hypot(w / 2, h);
                const float inside = std::min(side, h - py);
                return std::min(inside, thick - inside);
            });
            break;
        case Kind::Text:
        {
            const Font& font = Face(item.bold);
            DrawText(canvas, font, item.bold, h / font.capital, x, int(std::lround(y + h / 2)), item.text, item.colour);
            break;
        }
        }
    }
}
