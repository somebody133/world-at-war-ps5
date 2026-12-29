// The on-screen keyboard (keyboard.h).
#ifdef MW2_PS5
#include "keyboard.h"

#include <algorithm>
#include <atomic>
#include <mutex>

namespace
{
    constexpr uint32_t kUsers = 4;
    // XINPUT_GAMEPAD's bits, which the title's reads give, and the
    // PlayStation's button at each.
    constexpr uint16_t kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kOptions = 0x0010, kL1 = 0x0100,
                       kCross = 0x1000, kCircle = 0x2000, kSquare = 0x4000, kTriangle = 0x8000;
    constexpr int kColumns = 10, kRows = 4;
    constexpr const char* kLow[kRows] = { "1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm-_." };
    constexpr const char* kHigh[kRows] = { "!@#$%&*()+", "QWERTYUIOP", "ASDFGHJKL\"", "ZXCVBNM:?/" };

    std::mutex g_lock;
    std::atomic<bool> g_open{ false };
    std::atomic<uint64_t> g_version{ 1 };
    ps5::keyboard::Ask g_ask;
    int g_row = 1, g_column = 0;
    bool g_shift = false;
    uint16_t g_held[kUsers]{};
    bool g_swallow[kUsers]{};

    // A letter the keyboard has no key for would be a gap: the title's text is
    // UTF-16, the fonts here have ASCII.
    std::string Plain(const std::string& text, size_t most)
    {
        std::string out;
        for (const char c : text)
            if (c >= 32 && c < 127 && out.size() < most) out += c;
        return out;
    }
}

bool ps5::keyboard::Open(Ask ask)
{
    std::lock_guard lock(g_lock);
    if (g_open || !screen::Claim(screen::Which::Keyboard)) return false;
    ask.most = std::clamp<size_t>(ask.most, 1, 64);
    ask.text = Plain(ask.text, ask.most);
    ask.user = std::min(ask.user, kUsers - 1);
    // What is held as it opens belongs to what asked for it.
    g_held[ask.user] = 0xFFFF;
    g_ask = std::move(ask);
    g_row = 1;
    g_column = 0;
    g_shift = g_ask.capital && g_ask.text.empty();
    g_version++;
    g_open = true;
    return true;
}

bool ps5::keyboard::Input(uint32_t user, uint16_t buttons)
{
    if (user >= kUsers) return false;
    std::unique_lock lock(g_lock);
    const uint16_t pressed = uint16_t(buttons & ~g_held[user]);
    g_held[user] = buttons;
    if (!g_open)
    {
        if (g_swallow[user]) g_swallow[user] = buttons != 0;
        return g_swallow[user];
    }
    if (user != g_ask.user || !pressed) return true;
    g_version++;
    if (pressed & (kOptions | kCircle))
    {
        const bool done = pressed & kOptions;
        for (uint32_t i = 0; i < kUsers; i++) g_swallow[i] = g_held[i] != 0;
        const Ask ask = std::move(g_ask);
        g_ask = {};
        g_open = false;
        lock.unlock();
        screen::Release(screen::Which::Keyboard);
        if (ask.answer) ask.answer(done, ask.text);
        return true;
    }
    if (pressed & kUp) g_row = (g_row + kRows - 1) % kRows;
    if (pressed & kDown) g_row = (g_row + 1) % kRows;
    if (pressed & kLeft) g_column = (g_column + kColumns - 1) % kColumns;
    if (pressed & kRight) g_column = (g_column + 1) % kColumns;
    if (pressed & kL1) g_shift = !g_shift;
    if ((pressed & kSquare) && !g_ask.text.empty()) g_ask.text.pop_back();
    if (g_ask.text.size() >= g_ask.most) return true;
    if (pressed & kTriangle) g_ask.text += ' ';
    else if (pressed & kCross)
    {
        g_ask.text += (g_shift ? kHigh : kLow)[g_row][g_column];
        // One capital, as a phone's keyboard gives.
        if (g_row > 0) g_shift = false;
    }
    return true;
}

bool ps5::keyboard::Picture(uint32_t windowHeight, screen::Image& image)
{
    if (!screen::Drawn() || !g_open.load(std::memory_order_relaxed)) return false;
    std::lock_guard lock(g_lock);
    if (!g_open) return false;
    const uint32_t height = std::max<uint32_t>(200, windowHeight * 50 / 100) & ~1u;
    const uint64_t version = g_version.load();
    if (image.version == version && image.height == height) return true;

    using screen::Font;
    screen::Sheet sheet(image, height, 520, 340, version);
    sheet.Frame(g_ask.title.empty() ? "Enter text" : g_ask.title);
    // The end of the text, when all of it does not fit.
    std::string shown = g_ask.text;
    while (sheet.Width(Font::Entry, shown + "_") > 440 && !shown.empty()) shown.erase(0, 1);
    sheet.Fill(28, 68, 492, 102, screen::kBar);
    const float end = sheet.Text(Font::Entry, 36, 70, screen::kWhite, shown);
    if (g_ask.text.size() < g_ask.most) sheet.Text(Font::Entry, end, 70, screen::kAmber, "_");
    for (int row = 0; row < kRows; row++)
        for (int column = 0; column < kColumns; column++)
        {
            const float x = 28 + float(column) * 46.6f, y = 112 + float(row) * 38;
            const bool chosen = row == g_row && column == g_column;
            sheet.Fill(x, y, x + 43, y + 34, chosen ? screen::kAmber : screen::kBar);
            const std::string key(1, (g_shift ? kHigh : kLow)[row][column]);
            sheet.Text(Font::Entry, x + 21.5f - sheet.Width(Font::Entry, key) / 2, y + 2,
                       chosen ? screen::kBack : screen::kWhite, key);
        }
    const std::string left = std::to_string(g_ask.text.size()) + " of " + std::to_string(g_ask.most);
    sheet.Text(Font::Small, 492 - sheet.Width(Font::Small, left), 272, screen::kDim, left);
    sheet.Text(Font::Small, 29, 272, screen::kDim, "Triangle: space     Square: delete     L1: capitals");
    sheet.Buttons(306, { { "X", "Type" }, { "Options", "Done" }, { "O", "Cancel" } });
    screen::Dump("keyboard", image);
    return true;
}
#endif  // MW2_PS5
