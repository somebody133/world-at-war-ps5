#pragma once
// The builder's picture: boxes, text and a few round shapes, drawn by the processor into memory. The console copies it
// to the display as it is and a PC writes it to a file, so what a test shows is what the console shows.
#include <cstdint>
#include <string>
#include <vector>

using Colour = uint32_t;    // 0xRRGGBB

struct Canvas
{
    int width = 3840, height = 2160;
    std::vector<uint32_t> pixels;       // 0xFFRRGGBB
};

// What a page has on it, in the order it is drawn. Everything is laid out on 3840x2160.
class Pen
{
public:
    void Box(int x, int y, int w, int h, Colour colour) { items.push_back({ Kind::Box, x, y, w, h, 0, colour, false, {} }); }
    // The outline of a box whose ends are half circles; a circle when it is as wide as it is high.
    void Pill(int x, int y, int w, int h, int thick, Colour colour) { items.push_back({ Kind::Pill, x, y, w, h, thick, colour, false, {} }); }
    // The two strokes of an X that fills the square.
    void Strokes(int x, int y, int size, int thick, Colour colour) { items.push_back({ Kind::Strokes, x, y, size, size, thick, colour, false, {} }); }
    // A filled box with round corners.
    void Round(int x, int y, int w, int h, int radius, Colour colour) { items.push_back({ Kind::Round, x, y, w, h, radius, colour, false, {} }); }
    // The outline of a triangle that stands on its base and fills the box.
    void Triangle(int x, int y, int w, int h, int thick, Colour colour) { items.push_back({ Kind::Triangle, x, y, w, h, thick, colour, false, {} }); }
    // One line: `capital` is the height of its capital letters, and `middle` is where their middle is.
    void Text(int x, int middle, int capital, const std::string& text, Colour colour, bool bold = false)
    {
        items.push_back({ Kind::Text, x, middle, 0, capital, 0, colour, bold, text });
    }
    static int Width(int capital, const std::string& text, bool bold = false);

    // All of it, on a canvas of any size.
    void Draw(Canvas& canvas) const;
    bool operator==(const Pen&) const = default;

private:
    enum class Kind { Box, Pill, Strokes, Round, Triangle, Text };
    struct Item
    {
        Kind kind;
        int x, y, w, h, thick;
        Colour colour;
        bool bold;
        std::string text;
        bool operator==(const Item&) const = default;
    };
    std::vector<Item> items;
};
