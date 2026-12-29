// Invitations on the screen (invite.h).
#ifdef MW2_PS5
#include "invite.h"
#include "ps5.h"
#include "../log.h"
#include "../online/service.h"
#include "../signin.h"
#include "../waw_lobby.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <utility>

namespace
{
    using Clock = std::chrono::steady_clock;
    constexpr uint32_t kUsers = 4;
    constexpr uint16_t kA = 0x1000, kB = 0x2000;
    // How long the other program may take to start.
    constexpr int64_t kStarts = 180;
    constexpr auto kInMiddle = std::chrono::seconds(10);
#ifdef WAW_TITLE_MP
    constexpr online::Program kThis = online::Program::Multiplayer;
#else
    constexpr online::Program kThis = online::Program::Campaign;
#endif

    std::mutex g_lock;
    std::atomic<bool> g_open{ false };
    online::Invitation g_asked;          // the one the question is about
    std::atomic<uint64_t> g_version{ 1 };
    uint16_t g_held[kUsers]{};
    bool g_swallow[kUsers]{};

    bool Waiting(online::Invitation& one)
    {
        online::Service* service = online::Started();
        return service && service->Waiting(one);
    }

    bool Elsewhere(const online::Invitation& one) { return one.program != online::Program::Unknown && one.program != kThis; }

    // As much of a name as fits, in letters the fonts have.
    std::string Shown(const std::string& name)
    {
        std::string text;
        for (const char c : name) if (c >= ' ' && c < 127) text += c;
        if (text.find_first_not_of(' ') == std::string::npos) text = "A player";
        return text.size() > 15 ? text.substr(0, 14) + ".." : text;
    }

    void ShutLocked()
    {
        g_open = false;
        for (uint32_t user = 0; user < kUsers; user++) g_swallow[user] = g_held[user] != 0;
        g_version++;
        screen::Release(screen::Which::Invite);
    }
}

std::string ps5::invite::Written(const online::Invite& invite, int64_t now)
{
    char part[40];
    std::snprintf(part, sizeof part, "%lld %016llx ", static_cast<long long>(now), static_cast<unsigned long long>(invite.inviter));
    std::string text = part;
    for (const uint8_t byte : invite.session)
    {
        std::snprintf(part, sizeof part, "%02x", byte);
        text += part;
    }
    return text;
}

bool ps5::invite::Read(const std::string& text, int64_t now, online::Invite& invite)
{
    long long when = 0;
    unsigned long long inviter = 0;
    int at = 0;
    if (std::sscanf(text.c_str(), "%lld %16llx %n", &when, &inviter, &at) != 2 || !at || when > now || now - when > kStarts) return false;
    if (text.size() != size_t(at) + sizeof invite.session * 2 || text.find_first_not_of("0123456789abcdef", size_t(at)) != std::string::npos) return false;
    for (size_t i = 0; i < sizeof invite.session; i++)
        invite.session[i] = uint8_t(std::stoul(text.substr(size_t(at) + i * 2, 2), nullptr, 16));
    invite.inviter = inviter;
    invite.fromInvite = true;
    return true;
}

void ps5::invite::Begin()
{
    const std::string left = ps5::process::TakeInvite();
    if (left.empty()) return;
    online::Invite invite;
    online::Service* service = online::Started();
    if (!Read(left, int64_t(std::time(nullptr)), invite)) LOGW("invite: what the title's other program left is too old");
    else if (!service) LOGW("invite: accepted in the title's other program, and there is no network here");
    else
    {
        LOGI("invite: accepted in the title's other program, taken up here");
        service->Take(invite);
    }
}

bool ps5::invite::Input(uint32_t user, uint16_t buttons)
{
    if (user >= kUsers) return false;
    std::unique_lock lock(g_lock);
    const uint16_t pressed = uint16_t(buttons & ~g_held[user]);
    g_held[user] = buttons;
    if (!g_open)
    {
        if (g_swallow[user]) { g_swallow[user] = buttons != 0; return g_swallow[user]; }
        if (user != 0 || !(pressed & signin::kGuide) || !Waiting(g_asked) || !screen::Claim(screen::Which::Invite)) return false;
        g_open = true;
        g_version++;
        LOGI("invite: the question opens");
        return true;
    }
    // Withdrawn, or its time is up.
    online::Invitation now;
    if (!Waiting(now)) { ShutLocked(); return true; }
    if (user != 0) return true;
    if (pressed & signin::kGuide) ShutLocked();        // not now: it still waits
    else if (pressed & (kA | kB))
    {
        const online::Invitation asked = g_asked;
        const bool accepts = pressed & kA, elsewhere = Elsewhere(asked);
        ShutLocked();
        online::Service* service = online::Started();
        if (!service) return true;
        service->Answer(asked.id, accepts && !elsewhere);
        if (accepts && elsewhere)
        {
            lock.unlock();
            LOGI("invite: accepted, in the title's other program");
            if (ps5::process::LeaveInvite(Written(asked.invite, int64_t(std::time(nullptr)))))
                ps5::process::ChangeTo(asked.program == online::Program::Multiplayer ? "default_mp.xex" : "default.xex", false);
        }
    }
    return true;
}

bool ps5::invite::Picture(uint32_t windowHeight, screen::Image& image)
{
    if (!screen::Drawn() || !g_open.load(std::memory_order_relaxed)) return false;
    std::lock_guard lock(g_lock);
    if (!g_open) return false;
    constexpr float kTall = 226;
    const uint32_t height = std::max<uint32_t>(160, uint32_t(float(windowHeight) * 0.00153f * kTall)) & ~1u;
    const uint64_t version = g_version.load();
    if (image.version == version && image.height == height) return true;
    using screen::Font;
    screen::Sheet sheet(image, height, 450, kTall, version);
    sheet.Frame("Invitation");
    sheet.Text(Font::Entry, 28, 76, screen::kWhite, Shown(g_asked.name) + " invites you to play.");
    if (Elsewhere(g_asked))
    {
        const bool multiplayer = g_asked.program == online::Program::Multiplayer;
        sheet.Text(Font::Small, 29, 116, screen::kAmber, multiplayer ? "It is in Multiplayer." : "It is in the campaign, co-op or Zombies.");
        sheet.Text(Font::Small, 29, 142, screen::kDim, multiplayer ? "This closes the campaign and starts Multiplayer." : "This closes Multiplayer and starts the campaign menu.");
    }
    else
        sheet.Text(Font::Small, 29, 116, screen::kDim, "If you accept, you leave the match you are in.");
    sheet.Buttons(kTall - 34, { { "X", "Accept" }, { "O", "Decline" } });
    screen::Dump("invite", image);
    return true;
}

namespace
{
    // The presenter's own.
    bool g_middle = false;
}

const screen::Image* ps5::invite::Banner(uint32_t windowHeight, Clock::time_point now)
{
    // Asked for once a frame; the service is, five times a second.
    static Clock::time_point asked{}, last{};
    static Clock::duration seen{};
    static bool waits = false;
    static screen::Image image;
    static online::Invitation one;
    // It waits for whatever is open, and is not laid over it.
    if (!screen::Drawn() || screen::AnyOpen()) { last = {}; return nullptr; }
    if (now - asked >= std::chrono::milliseconds(200))
    {
        asked = now;
        online::Invitation next;
        const bool had = std::exchange(waits, Waiting(next));
        if (waits && (!had || next.id != one.id || next.name != one.name))
        {
            seen = {};
            last = {};
            image.height = 0;
        }
        one = next;
    }
    if (!waits) return nullptr;
    // In the middle where it cannot be missed, then out of the way of a match
    // that goes on: the time counts while it is to be seen.
    if (last != Clock::time_point{}) seen += now - last;
    last = now;
    const bool middle = seen < kInMiddle;
    const float tall = middle ? 112 : 56;
    const uint32_t height = (middle ? std::max<uint32_t>(88, uint32_t(float(windowHeight) * 0.00153f * tall))
                                    : std::max<uint32_t>(44, windowHeight / 13)) & ~1u;
    if (image.height != height || middle != g_middle)
    {
        g_middle = middle;
        const float wide = middle ? 450 : 330;
        screen::Sheet sheet(image, height, wide, tall, image.version + 1);
        sheet.Fill(0, 0, wide, tall, screen::kBack);
        sheet.Fill(0, 0, middle ? 8 : 5, tall, screen::kAmber);
        const std::string who = Shown(one.name) + " invites you to play";
        if (middle)
        {
            sheet.Text(screen::Font::Entry, 28, 20, screen::kWhite, who);
            sheet.Text(screen::Font::Entry, 28, 58, screen::kAmber, "Options + touch pad to answer");
        }
        else
        {
            sheet.Text(screen::Font::Small, 18, 6, screen::kWhite, who);
            sheet.Text(screen::Font::Small, 18, 29, screen::kDim, "Options + touch pad to answer");
        }
        screen::Dump("invite-banner", image);
    }
    return &image;
}

int32_t ps5::invite::Top(uint32_t windowHeight, uint32_t height, bool plays)
{
    if (!g_middle) return int32_t(windowHeight / 54);
    const int32_t middle = (int32_t(windowHeight) - int32_t(height)) / 2;
    // Well above the sights: its own middle a quarter of the way down.
    return plays ? int32_t(windowHeight / 4) - int32_t(height / 2) : middle;
}

bool ps5::invite::Plays()
{
#ifdef WAW_TITLE_MP
    return waw::MatchNow() != waw::Match::None;
#else
    // Nothing here says whether a mission runs, and in one it is in the way.
    return true;
#endif
}
#endif  // MW2_PS5
