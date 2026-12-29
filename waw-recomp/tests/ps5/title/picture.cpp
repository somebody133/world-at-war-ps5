#include "picture.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace
{
    struct Colour { float r, g, b; };
    constexpr Colour kInk{ 0.90f, 0.92f, 0.94f }, kDim{ 0.36f, 0.40f, 0.46f }, kPass{ 0.25f, 0.80f, 0.45f },
                     kFail{ 0.95f, 0.30f, 0.25f }, kPanel{ 0.10f, 0.12f, 0.15f }, kLit{ 0.98f, 0.75f, 0.20f };

    // 5x7, a row a byte, the left dot the highest of five bits.
    struct Glyph { char c; uint8_t rows[7]; };
    constexpr Glyph kFont[] = {
        {'A',{14,17,17,31,17,17,17}},{'B',{30,17,17,30,17,17,30}},{'C',{14,17,16,16,16,17,14}},{'D',{30,17,17,17,17,17,30}},
        {'E',{31,16,16,30,16,16,31}},{'F',{31,16,16,30,16,16,16}},{'G',{14,17,16,23,17,17,15}},{'H',{17,17,17,31,17,17,17}},
        {'I',{14,4,4,4,4,4,14}},{'J',{7,2,2,2,2,18,12}},{'K',{17,18,20,24,20,18,17}},{'L',{16,16,16,16,16,16,31}},
        {'M',{17,27,21,21,17,17,17}},{'N',{17,17,25,21,19,17,17}},{'O',{14,17,17,17,17,17,14}},{'P',{30,17,17,30,16,16,16}},
        {'Q',{14,17,17,17,21,18,13}},{'R',{30,17,17,30,20,18,17}},{'S',{15,16,16,14,1,1,30}},{'T',{31,4,4,4,4,4,4}},
        {'U',{17,17,17,17,17,17,14}},{'V',{17,17,17,17,17,10,4}},{'W',{17,17,17,21,21,21,10}},{'X',{17,17,10,4,10,17,17}},
        {'Y',{17,17,17,10,4,4,4}},{'Z',{31,1,2,4,8,16,31}},{'0',{14,17,19,21,25,17,14}},{'1',{4,12,4,4,4,4,14}},
        {'2',{14,17,1,2,4,8,31}},{'3',{31,2,4,2,1,17,14}},{'4',{2,6,10,18,31,2,2}},{'5',{31,16,30,1,1,17,14}},
        {'6',{6,8,16,30,17,17,14}},{'7',{31,1,2,4,8,8,8}},{'8',{14,17,17,14,17,17,14}},{'9',{14,17,17,15,1,2,12}},
        {'.',{0,0,0,0,0,12,12}},{',',{0,0,0,0,12,4,8}},{':',{0,12,12,0,12,12,0}},{'-',{0,0,0,31,0,0,0}},
        {'/',{0,1,2,4,8,16,0}},{'%',{24,25,2,4,8,19,3}},{'(',{2,4,8,8,8,4,2}},{')',{8,4,2,2,2,4,8}},{'+',{0,4,4,31,4,4,0}},
    };

    struct Pen
    {
        VkCommandBuffer commands;
        PFN_vkCmdClearAttachments clear;
        VkExtent2D extent;
        std::vector<VkClearRect> rects;
        Colour colour{};

        void Flush()
        {
            if (rects.empty()) return;
            VkClearAttachment what{};
            what.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            what.clearValue.color = { { colour.r, colour.g, colour.b, 1.0f } };
            clear(commands, 1, &what, uint32_t(rects.size()), rects.data());
            rects.clear();
        }
        void Use(Colour next) { Flush(); colour = next; }
        // Held inside the picture: a clear outside the render area is invalid.
        void Box(int x, int y, int w, int h)
        {
            const int x1 = std::clamp(x + w, 0, int(extent.width)), y1 = std::clamp(y + h, 0, int(extent.height));
            x = std::clamp(x, 0, int(extent.width)); y = std::clamp(y, 0, int(extent.height));
            if (x1 <= x || y1 <= y) return;
            rects.push_back({ { { x, y }, { uint32_t(x1 - x), uint32_t(y1 - y) } }, 0, 1 });
        }
        void Text(int x, int y, int dot, const std::string& text)
        {
            for (char c : text)
            {
                for (const Glyph& glyph : kFont)
                {
                    if (glyph.c != char(std::toupper(static_cast<unsigned char>(c)))) continue;
                    for (int row = 0; row < 7; row++)
                        for (int from = 0; from < 5; from++)
                        {
                            if (!(glyph.rows[row] >> (4 - from) & 1)) continue;
                            int to = from;
                            while (to < 4 && (glyph.rows[row] >> (3 - to) & 1)) to++;
                            Box(x + from * dot, y + row * dot, (to - from + 1) * dot, dot);
                            from = to;
                        }
                }
                x += 6 * dot;
            }
        }
    };
}

void picture::Draw(VkCommandBuffer commands, PFN_vkCmdClearAttachments clear, VkExtent2D extent, const State& state)
{
    Pen pen{ commands, clear, extent, {} };
    // Laid out on 3840x2160 and scaled to what the display gave.
    const auto at = [&](int v) { return int(int64_t(v) * extent.height / 2160); };
    const int w = int(extent.width), h = int(extent.height), dot = std::max(at(8), 1);

    pen.Use({ 0.04f, 0.05f, 0.07f });
    pen.Box(0, 0, w, h);

    // One pixel wide, at the very edge: a picture that is scaled or cropped
    // loses it.
    pen.Use(kInk);
    pen.Box(0, 0, w, 1); pen.Box(0, h - 1, w, 1); pen.Box(0, 0, 1, h); pen.Box(w - 1, 0, 1, h);

    pen.Text(at(160), at(120), dot * 2, "WAW PS5 TEST");
    // Lines one, two and four pixels wide, exact at any size: grey or uneven
    // when the picture is not shown pixel for pixel.
    {
        int x = w - at(160) - 3 * 340;
        for (int width : { 1, 2, 4 })
        {
            for (int i = 0; i < 320; i += width * 2) pen.Box(x + i, at(120), width, at(112));
            x += 340;
        }
    }

    int y = at(340);
    for (const Line& line : state.lines)
    {
        pen.Use(line.state == 1 ? kPass : line.state == 2 ? kFail : kDim);
        pen.Box(at(160), y, dot * 7, dot * 7);
        pen.Use(kInk);
        pen.Text(at(260), y, dot, line.text);
        y += dot * 11;
    }

    // The controller.
    const int cx = w - at(1240), cy = at(560);
    pen.Use(kPanel);
    pen.Box(cx - at(60), cy - at(60), at(1140), at(860));
    pen.Use(state.connected ? kInk : kFail);
    pen.Text(cx, cy, dot, state.connected ? "CONTROLLER" : "NO CONTROLLER");
    static constexpr struct { uint16_t bit; int x, y; const char* name; } kButtons[] = {
        { 0x0001, 120, 220, "U" }, { 0x0004, 0, 340, "L" }, { 0x0008, 240, 340, "R" }, { 0x0002, 120, 460, "D" },
        { 0x8000, 800, 220, "TR" }, { 0x4000, 680, 340, "SQ" }, { 0x2000, 920, 340, "O" }, { 0x1000, 800, 460, "X" },
        { 0x0100, 0, 110, "L1" }, { 0x0200, 920, 110, "R1" }, { 0x0020, 400, 220, "TP" }, { 0x0010, 540, 220, "OP" },
        { 0x0040, 400, 460, "L3" }, { 0x0080, 540, 460, "R3" } };
    for (const auto& button : kButtons)
    {
        const bool down = state.buttons & button.bit;
        pen.Use(down ? kLit : kDim);
        pen.Box(cx + at(button.x), cy + at(button.y), at(100), at(100));
        pen.Use(down ? kPanel : kInk);
        pen.Text(cx + at(button.x + (button.name[1] ? 6 : 30)), cy + at(button.y + 22), dot, button.name);
    }
    const auto stick = [&](int x, const float* v) {
        pen.Use(kDim);
        pen.Box(cx + at(x), cy + at(600), at(180), at(180));
        pen.Use(kLit);
        pen.Box(cx + at(x + 75) + int(v[0] * float(at(75))), cy + at(675) - int(v[1] * float(at(75))), at(30), at(30));
    };
    stick(0, state.left);
    stick(840, state.right);
    for (int i = 0; i < 2; i++)
    {
        pen.Use(kDim);
        pen.Box(cx + at(260 + i * 290), cy + at(660), at(260), at(60));
        pen.Use(kLit);
        pen.Box(cx + at(260 + i * 290), cy + at(660), int(state.triggers[i] * float(at(260))), at(60));
    }

    // Eight pixels a frame: it stutters or tears where frames are missed.
    pen.Use(kPanel);
    pen.Box(0, h - at(200), w, at(80));
    pen.Use(kLit);
    pen.Box(int(state.frame * 8 % uint64_t(w)), h - at(200), at(40), at(80));
    pen.Flush();
}
