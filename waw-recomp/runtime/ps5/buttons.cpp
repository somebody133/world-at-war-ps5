// The PlayStation's buttons in the title's font (buttons.h).
#ifdef MW2_PS5
#include "buttons.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace
{
    using namespace ps5::buttons;

    constexpr uint32_t kFontWidth = 512, kFontHeight = 1024;
    // A button is some 32 texels, and three times that in a 3840x2160 frame.
    constexpr uint32_t kFontLarger = 3, kPadSide = 512, kPadLarger = 2, kSmallSide = 32, kSmallLarger = 4;

    enum class Button
    {
        Cross, Circle, Square, Triangle, L1, R1, L2, R2, L3, R3, Options, TouchPad, Up, Down, Left, Right,
    };

    // The first and the last texel of a cell. The font's glyphs name a cell by
    // the middles of the same texels.
    struct Cell { Button button; uint32_t x0, y0, x1, y1; };
    constexpr Cell kCells[] = {
        // The large fonts' four.
        { Button::Cross, 86, 147, 128, 189 },     { Button::Circle, 132, 147, 174, 189 },
        { Button::Square, 178, 147, 220, 189 },   { Button::Triangle, 224, 147, 266, 189 },
        // The small fonts' four.
        { Button::Cross, 340, 221, 372, 253 },    { Button::Circle, 374, 221, 406, 253 },
        { Button::Square, 408, 221, 440, 253 },   { Button::Triangle, 442, 221, 474, 253 },
        // Every font's.
        { Button::L1, 476, 221, 508, 253 },       { Button::R1, 86, 229, 118, 261 },
        { Button::L2, 120, 229, 152, 261 },       { Button::R2, 154, 229, 186, 261 },
        { Button::Up, 188, 229, 220, 261 },       { Button::Down, 222, 229, 254, 261 },
        { Button::Left, 0, 242, 32, 274 },        { Button::Right, 34, 242, 66, 274 },
        { Button::L3, 280, 147, 334, 180 },       { Button::R3, 338, 147, 392, 180 },
        { Button::Options, 420, 287, 452, 314 },  { Button::TouchPad, 268, 291, 300, 318 },
    };

    struct Colour { float r, g, b; };
    constexpr Colour kBody{ 30, 32, 40 }, kEdge{ 150, 155, 168 }, kInk{ 240, 242, 248 }, kDim{ 88, 92, 104 };
    constexpr Colour kBlue{ 122, 178, 236 }, kRed{ 240, 104, 104 }, kPink{ 226, 146, 204 }, kGreen{ 84, 206, 172 };

    // Distances to a shape's edge, negative inside, in units of half a cell's
    // height; the middle of the cell is 0, 0 and down is positive.
    struct Point { float x, y; };
    float Length(float x, float y) { return std::sqrt(x * x + y * y); }
    float Disc(Point p, float radius) { return Length(p.x, p.y) - radius; }
    float Box(Point p, Point half, float round)
    {
        const float x = std::abs(p.x) - half.x + round, y = std::abs(p.y) - half.y + round;
        return Length(std::max(x, 0.0f), std::max(y, 0.0f)) + std::min(std::max(x, y), 0.0f) - round;
    }
    float Line(Point p, Point a, Point b)
    {
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float along = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
        return Length(p.x - a.x - dx * along, p.y - a.y - dy * along);
    }
    // The inside of three corners given clockwise as the picture is seen.
    float Corners(Point p, const Point (&c)[3])
    {
        float edge = 1e9f, outside = -1e9f;
        for (int i = 0; i < 3; i++)
        {
            const Point a = c[i], b = c[(i + 1) % 3];
            edge = std::min(edge, Line(p, a, b));
            outside = std::max(outside, (b.y - a.y) * (p.x - a.x) - (b.x - a.x) * (p.y - a.y));
        }
        return outside > 0 ? edge : -edge;
    }

    // One letter or digit as strokes, half a unit wide and one high.
    float Letter(Point p, char c)
    {
        float d = 1e9f;
        const auto line = [&](float ax, float ay, float bx, float by) { d = std::min(d, Line(p, { ax, ay }, { bx, by })); };
        switch (c)
        {
        case 'L': line(-.22f, -.5f, -.22f, .5f); line(-.22f, .5f, .24f, .5f); break;
        case 'R':
            line(-.24f, -.5f, -.24f, .5f); line(-.24f, -.5f, .04f, -.5f); line(.04f, -.5f, .22f, -.38f);
            line(.22f, -.38f, .22f, -.14f); line(.22f, -.14f, .04f, -.02f); line(.04f, -.02f, -.24f, -.02f);
            line(0, -.02f, .25f, .5f);
            break;
        case '1': line(-.18f, -.3f, .04f, -.5f); line(.04f, -.5f, .04f, .5f); break;
        case '2':
            line(-.22f, -.3f, -.12f, -.46f); line(-.12f, -.46f, .1f, -.5f); line(.1f, -.5f, .23f, -.34f);
            line(.23f, -.34f, .2f, -.12f); line(.2f, -.12f, -.24f, .5f); line(-.24f, .5f, .25f, .5f);
            break;
        case '3':
            line(-.22f, -.42f, -.02f, -.5f); line(-.02f, -.5f, .2f, -.4f); line(.2f, -.4f, .2f, -.14f);
            line(.2f, -.14f, -.04f, -.02f); line(-.04f, -.02f, .22f, .12f); line(.22f, .12f, .22f, .38f);
            line(.22f, .38f, -.02f, .5f); line(-.02f, .5f, -.24f, .42f);
            break;
        }
        return d;
    }

    // One texel of the redrawn picture, painted over from the back.
    struct Paint
    {
        float unit;                         // texels in one unit
        float r = 0, g = 0, b = 0, a = 0;   // colour times alpha
        void Fill(float distance, Colour c)
        {
            const float cover = std::clamp(0.5f - distance * unit, 0.0f, 1.0f);
            r = c.r * cover + r * (1 - cover);
            g = c.g * cover + g * (1 - cover);
            b = c.b * cover + b * (1 - cover);
            a = cover + a * (1 - cover);
        }
        void Stroke(float distance, float width, Colour c) { Fill(std::abs(distance) - width / 2, c); }
        void Into(uint8_t* texel) const
        {
            // Clear texels keep the body's colour: a filter that reaches one
            // takes no white edge from it.
            const float full = a > 0 ? 1 / a : 0;
            texel[0] = uint8_t(full ? r * full + .5f : kBody.r);
            texel[1] = uint8_t(full ? g * full + .5f : kBody.g);
            texel[2] = uint8_t(full ? b * full + .5f : kBody.b);
            texel[3] = uint8_t(a * 255 + .5f);
        }
    };

    void Label(Paint& paint, Point p, char letter, char digit, float height)
    {
        const float d = std::min(Letter({ (p.x + .36f * height) / height, p.y / height }, letter),
                                 Letter({ (p.x - .36f * height) / height, p.y / height }, digit)) * height;
        paint.Fill(d - .075f, kInk);
    }

    void Draw(Paint& paint, Point p, Button button)
    {
        constexpr float kThin = .07f, kStroke = .17f;
        const auto disc = [&] { paint.Fill(Disc(p, .97f), kBody); paint.Stroke(Disc(p, .93f), kThin, kEdge); };
        const auto plate = [&](Point half, float round)
        {
            paint.Fill(Box(p, half, round), kBody);
            paint.Stroke(Box(p, { half.x - kThin / 2, half.y - kThin / 2 }, round), kThin, kEdge);
        };
        switch (button)
        {
        case Button::Cross:
            disc();
            paint.Fill(std::min(Line(p, { -.4f, -.4f }, { .4f, .4f }), Line(p, { -.4f, .4f }, { .4f, -.4f })) - kStroke / 2, kBlue);
            break;
        case Button::Circle: disc(); paint.Stroke(Disc(p, .47f), kStroke, kRed); break;
        case Button::Square: disc(); paint.Stroke(Box(p, { .42f, .42f }, .04f), kStroke, kPink); break;
        case Button::Triangle:
        {
            disc();
            const Point corners[3] = { { 0, -.54f }, { .5f, .33f }, { -.5f, .33f } };
            paint.Stroke(Corners(p, corners), kStroke, kGreen);
            break;
        }
        // The bumpers are wide and low, the triggers tall with a round top.
        case Button::L1: plate({ .97f, .66f }, .28f); Label(paint, p, 'L', '1', .72f); break;
        case Button::R1: plate({ .97f, .66f }, .28f); Label(paint, p, 'R', '1', .72f); break;
        case Button::L2: plate({ .84f, .97f }, p.y < 0 ? .62f : .16f); Label(paint, { p.x, p.y - .12f }, 'L', '2', .76f); break;
        case Button::R2: plate({ .84f, .97f }, p.y < 0 ? .62f : .16f); Label(paint, { p.x, p.y - .12f }, 'R', '2', .76f); break;
        case Button::L3: disc(); paint.Stroke(Disc(p, .78f), .04f, kDim); Label(paint, p, 'L', '3', .68f); break;
        case Button::R3: disc(); paint.Stroke(Disc(p, .78f), .04f, kDim); Label(paint, p, 'R', '3', .68f); break;
        case Button::Options:
            plate({ 1.05f, .8f }, .4f);
            for (const float y : { -.34f, 0.0f, .34f }) paint.Fill(Line(p, { -.52f, y }, { .52f, y }) - .075f, kInk);
            break;
        case Button::TouchPad:
            plate({ 1.13f, .85f }, .2f);
            paint.Fill(Disc(p, .17f), kInk);
            paint.Stroke(Disc(p, .42f), .09f, kInk);
            break;
        case Button::Up: case Button::Down: case Button::Left: case Button::Right:
            // Four keys, each pointing at the middle; the one meant is lit.
            for (const Button one : { Button::Up, Button::Right, Button::Down, Button::Left })
            {
                Point q = p;    // turned so that this key is the upper one
                if (one == Button::Down)  q = { -p.x, -p.y };
                if (one == Button::Left)  q = { -p.y, p.x };
                if (one == Button::Right) q = { p.y, -p.x };
                const Point tip[3] = { { -.27f, -.4f }, { .27f, -.4f }, { 0, -.12f } };
                const float key = std::min(Box({ q.x, q.y + .66f }, { .29f, .29f }, .1f), Corners(q, tip));
                paint.Fill(key, one == button ? kInk : kBody);
                paint.Stroke(key + .03f, .05f, one == button ? kInk : kEdge);
            }
            break;
        }
    }
}

bool ps5::buttons::On()
{
    static const bool own = [] { const char* text = std::getenv("MW2_XBOX_BUTTONS"); return text && std::strcmp(text, "1") == 0; }();
    return !own;
}

namespace
{
bool IsFont(const std::vector<uint8_t>& rgba)
{
    // Hundredths of a rectangle that are more than half opaque.
    const auto covered = [&](uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
    {
        uint32_t count = 0;
        for (uint32_t y = y0; y <= y1; y++)
            for (uint32_t x = x0; x <= x1; x++) count += rgba[(size_t(y) * kFontWidth + x) * 4 + 3] > 127;
        return count * 100 / ((x1 - x0 + 1) * (y1 - y0 + 1));
    };
    for (const Cell& cell : kCells)
        if (covered(cell.x0, cell.y0, cell.x1, cell.y1) < 15) return false;
    return covered(130, 150, 131, 186) < 10 && covered(176, 150, 177, 186) < 10 && covered(222, 150, 223, 186) < 10;
}

std::vector<uint8_t> RedrawFont(const std::vector<uint8_t>& rgba)
{
    constexpr uint32_t width = kFontWidth * kFontLarger, height = kFontHeight * kFontLarger;
    std::vector<uint8_t> out(size_t(width) * height * 4);
    // The letters as the GPU's own filter would enlarge them.
    for (uint32_t y = 0; y < height; y++)
    {
        const float v = std::clamp((y + .5f) / kFontLarger - .5f, 0.0f, kFontHeight - 1.0f);
        const uint32_t y0 = uint32_t(v), y1 = std::min(y0 + 1, kFontHeight - 1);
        for (uint32_t x = 0; x < width; x++)
        {
            const float u = std::clamp((x + .5f) / kFontLarger - .5f, 0.0f, kFontWidth - 1.0f);
            const uint32_t x0 = uint32_t(u), x1 = std::min(x0 + 1, kFontWidth - 1);
            const float right = u - x0, down = v - y0;
            for (int c = 0; c < 4; c++)
            {
                const auto at = [&](uint32_t tx, uint32_t ty) { return float(rgba[(size_t(ty) * kFontWidth + tx) * 4 + c]); };
                out[(size_t(y) * width + x) * 4 + c] =
                    uint8_t((at(x0, y0) * (1 - right) + at(x1, y0) * right) * (1 - down) +
                            (at(x0, y1) * (1 - right) + at(x1, y1) * right) * down + .5f);
            }
        }
    }
    for (const Cell& cell : kCells)
    {
        const float unit = (cell.y1 - cell.y0) * kFontLarger / 2.0f;
        const float middleX = (cell.x0 + cell.x1 + 1) * kFontLarger / 2.0f, middleY = (cell.y0 + cell.y1 + 1) * kFontLarger / 2.0f;
        for (uint32_t y = cell.y0 * kFontLarger; y < (cell.y1 + 1) * kFontLarger; y++)
            for (uint32_t x = cell.x0 * kFontLarger; x < (cell.x1 + 1) * kFontLarger; x++)
            {
                Paint paint{ unit };
                Draw(paint, { (x + .5f - middleX) / unit, (y + .5f - middleY) / unit }, cell.button);
                paint.Into(out.data() + (size_t(y) * width + x) * 4);
            }
    }
    return out;
}

// The two big pictures are drawn in the title's own texels, 512 each way.
float Joined(float a, float b, float round)
{
    const float h = std::max(round - std::abs(a - b), 0.0f) / round;
    return std::min(a, b) - h * h * round / 4;
}
float Plate(Point p, Point middle, Point half, float round) { return Box({ p.x - middle.x, p.y - middle.y }, half, round); }

constexpr float kMiddle = 257;
constexpr Point kKeys{ 134, 230 }, kLeftStick{ 195, 303 }, kRightStick{ 319, 303 }, kFace{ 380, 230 };

// A DualSense from the front, its face buttons and shoulders where the Xbox's
// are in the title's picture, so that the lines still find them. The stick and
// the arrows on the left change places, and Lines goes round accordingly.
void DrawController(Paint& paint, Point p)
{
    constexpr Colour kShell{ 236, 238, 243 }, kShade{ 176, 181, 192 }, kDark{ 38, 40, 48 }, kDeep{ 20, 21, 26 }, kMark{ 118, 123, 136 };
    const Point m{ kMiddle - std::abs(p.x - kMiddle), p.y };     // the left half, twice
    // The shoulders, behind the shell.
    paint.Fill(Plate(m, { 147, 141 }, { 24, 15 }, 9), kDark);
    paint.Stroke(Plate(m, { 147, 141 }, { 23, 14 }, 9), 1.5f, kMark);
    paint.Fill(Plate(m, { 136, 162 }, { 36, 12 }, 8), kShade);
    paint.Stroke(Plate(m, { 136, 162 }, { 35, 11 }, 8), 1.5f, kMark);
    // The shell: the middle and two grips.
    float shell = Plate(p, { kMiddle, 232 }, { 176, 68 }, 52);
    shell = Joined(shell, Line(m, { 112, 262 }, { 88, 360 }) - 37, 46);
    paint.Fill(shell, kShell);
    paint.Stroke(shell + 1.2f, 2.4f, kMark);
    // The dark part between the grips, with the sticks in it.
    float dark = Joined(Plate(p, { kMiddle, 282 }, { 62, 34 }, 20), Disc({ m.x - kLeftStick.x, m.y - kLeftStick.y }, 41), 20);
    paint.Fill(dark, kDark);
    for (const Point stick : { kLeftStick, kRightStick })
    {
        const Point q{ p.x - stick.x, p.y - stick.y };
        paint.Fill(Disc(q, 34), kDeep);
        paint.Fill(Disc(q, 28), kDark);
        paint.Stroke(Disc(q, 28), 2, kMark);
        paint.Stroke(Disc(q, 20), 1.5f, kMark);
    }
    paint.Fill(Plate(p, { kMiddle, 296 }, { 8, 5 }, 4), kMark);                   // the PS button
    // The touch pad, and Create and Options beside it.
    paint.Fill(Plate(p, { kMiddle, 203 }, { 60, 35 }, 10), { 246, 247, 250 });
    paint.Stroke(Plate(p, { kMiddle, 203 }, { 60, 35 }, 10), 2, kMark);
    paint.Fill(Plate(m, { 184, 184 }, { 4, 9 }, 4), kMark);
    // The arrows.
    for (int i = 0; i < 4; i++)
    {
        Point q{ p.x - kKeys.x, p.y - kKeys.y };
        for (int turn = 0; turn < i; turn++) q = { q.y, -q.x };
        const Point tip[3] = { { -9, -16 }, { 9, -16 }, { 0, -6 } };
        const float key = std::min(Box({ q.x, q.y + 24 }, { 10, 10 }, 3), Corners(q, tip));
        paint.Fill(key, kDark);
        paint.Stroke(key + .5f, 1, kMark);
    }
    // The four on the right.
    constexpr struct { Point at; Button button; } kFour[] = {
        { { 0, -33 }, Button::Triangle }, { { 33, 0 }, Button::Circle }, { { 0, 33 }, Button::Cross }, { { -33, 0 }, Button::Square },
    };
    for (const auto& one : kFour)
    {
        const Point q{ p.x - kFace.x - one.at.x, p.y - kFace.y - one.at.y };
        if (Length(q.x, q.y) > 20) continue;
        Paint small = paint;
        small.unit = paint.unit * 16;
        Draw(small, { q.x / 16, q.y / 16 }, one.button);
        small.unit = paint.unit;
        paint = small;
    }
}

// From each control to where the title writes what it does: the ends are the
// title's, the way there is this controller's.
void DrawLines(Paint& paint, Point p)
{
    constexpr Colour kLine{ 255, 255, 255 };
    static constexpr Point kWays[][5] = {
        { { 146, 131 }, { 98, 131 } }, { { 119, 157 }, { 83, 157 } },             // L2, L1
        { { 364, 131 }, { 414, 131 } }, { { 390, 157 }, { 427, 157 } },           // R2, R1
        { { 176, 303 }, { 82, 303 }, { 55, 276 }, { 55, 233 } },                  // the left stick
        { { 163, 230 }, { 180, 247 }, { 257, 247 }, { 257, 397 }, { 195, 397 } }, // the arrows
        { { 319, 303 }, { 319, 330 }, { 314, 369 } },                             // the right stick
        { { 214, 212 }, { 214, 75 } }, { { 330, 180 }, { 300, 150 }, { 300, 123 } },   // the touch pad, Options
        { { 393, 189 }, { 442, 204 } }, { { 427, 230 }, { 453, 239 } },           // Triangle, Circle
        { { 362, 232 }, { 459, 267 } }, { { 393, 268 }, { 462, 294 } },           // Square, Cross
    };
    float line = 1e9f, dot = 1e9f;
    for (const auto& way : kWays)
    {
        dot = std::min(dot, Disc({ p.x - way[0].x, p.y - way[0].y }, 3.5f));
        for (int i = 1; i < 5 && way[i].x > 0; i++) line = std::min(line, Line(p, way[i - 1], way[i]));
    }
    paint.Fill(std::min(line - 2, dot - 1.2f), { 0, 0, 0 });       // white lines cross a white shell
    paint.Fill(std::min(line - 1, dot), kLine);
}

template <class Texel>
std::vector<uint8_t> Drawn(uint32_t side, uint32_t larger, float unit, const Texel& draw)
{
    std::vector<uint8_t> out(size_t(side) * larger * side * larger * 4);
    for (uint32_t y = 0; y < side * larger; y++)
        for (uint32_t x = 0; x < side * larger; x++)
        {
            Paint paint{ unit };
            draw(paint, Point{ (x + .5f) / larger, (y + .5f) / larger });
            paint.Into(out.data() + (size_t(y) * side * larger + x) * 4);
        }
    return out;
}
}

bool ps5::buttons::MayBe(uint32_t width, uint32_t height, const uint8_t* block)
{
    if (!(width == kFontWidth && height == kFontHeight) && !(width == kPadSide && height == kPadSide) &&
        !(width == kSmallSide && height == kSmallSide)) return false;
    // The font is told by its cells alone; its first block is not known.
    if (height == kFontHeight) return true;
    // The first texel's alpha: two ends, and three bits a texel between them.
    const uint32_t a = block[0], b = block[1], code = block[2] & 7;
    if (code == 0) return a < 16;
    if (code == 1) return b < 16;
    if (a > b) return ((8 - code) * a + (code - 1) * b) / 7 < 16;
    return code == 6 || (code != 7 && ((6 - code) * a + (code - 1) * b) / 5 < 16);
}

ps5::buttons::Picture ps5::buttons::Which(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height)
{
    if (rgba.size() != size_t(width) * height * 4) return Picture::None;
    if (width == kFontWidth && height == kFontHeight) return IsFont(rgba) ? Picture::Font : Picture::None;
    const auto at = [&](uint32_t x, uint32_t y) { return rgba.data() + (size_t(y) * width + x) * 4; };
    const auto clear = [&](uint32_t x, uint32_t y) { return at(x, y)[3] < 32; };
    if (!clear(0, 0) || !clear(width - 1, 0) || !clear(0, height - 1) || !clear(width - 1, height - 1)) return Picture::None;
    // Texels near a place that a test holds for, of a square nine across.
    const auto near = [&](uint32_t x, uint32_t y, const auto& holds)
    {
        int count = 0;
        for (uint32_t v = y - 4; v <= y + 4; v++)
            for (uint32_t u = x - 4; u <= x + 4; u++) count += at(u, v)[3] > 127 && holds(at(u, v));
        return count;
    };
    const auto green = [](const uint8_t* t) { return t[1] > t[0] + 24 && t[1] > t[2] + 24; };
    if (width == kPadSide && height == kPadSide)
    {
        const auto red = [](const uint8_t* t) { return t[0] > t[1] + 24 && t[0] > t[2] + 24; };
        const auto blue = [](const uint8_t* t) { return t[2] > t[0] + 24 && t[2] > t[1]; };
        const auto yellow = [](const uint8_t* t) { return t[0] > t[2] + 24 && t[1] > t[2] + 24; };
        if (near(377, 258, green) > 12 && near(410, 226, red) > 12 && near(345, 227, blue) > 12 && near(378, 195, yellow) > 12)
            return Picture::Controller;
        // Lines: white where they run, and next to nothing opaque in all.
        const auto white = [](const uint8_t* t) { return t[0] > 180 && t[1] > 180 && t[2] > 180; };
        for (const auto& [x, y] : { std::pair{ 214u, 140u }, { 195u, 350u }, { 95u, 233u }, { 390u, 131u }, { 314u, 340u }, { 300u, 170u } })
            if (near(x, y, white) < 7) return Picture::None;
        size_t opaque = 0;
        for (size_t i = 3; i < rgba.size(); i += 4) opaque += rgba[i] > 127;
        return opaque < rgba.size() / 4 / 20 ? Picture::Lines : Picture::None;
    }
    if (width == kSmallSide && height == kSmallSide)
    {
        // A green ball: opaque to near the edges, green all round its A.
        int rim = 0;
        for (const auto& [x, y] : { std::pair{ 6u, 10u }, { 25u, 10u }, { 5u, 18u }, { 26u, 18u } })
            rim += at(x, y)[3] > 127 && green(at(x, y));
        const auto pale = [](const uint8_t* t) { return t[0] > 150 && t[2] > 150; };
        return rim == 4 && near(16, 16, pale) > 8 ? Picture::Button : Picture::None;
    }
    return Picture::None;
}

std::vector<uint8_t> ps5::buttons::Redraw(Picture picture, const std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height)
{
    const uint32_t larger = picture == Picture::Font ? kFontLarger : picture == Picture::Button ? kSmallLarger : kPadLarger;
    width *= larger;
    height *= larger;
    switch (picture)
    {
    case Picture::Font: return RedrawFont(rgba);
    case Picture::Controller: return Drawn(kPadSide, larger, float(larger), DrawController);
    case Picture::Lines: return Drawn(kPadSide, larger, float(larger), DrawLines);
    case Picture::Button:
        return Drawn(kSmallSide, larger, 14.0f * larger, [](Paint& paint, Point p)
                     { Draw(paint, { (p.x - 16) / 14, (p.y - 16) / 14 }, Button::Cross); });
    case Picture::None: break;
    }
    return rgba;
}
#endif  // MW2_PS5
