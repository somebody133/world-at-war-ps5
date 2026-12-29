// Invitations on a PlayStation 5's screen (runtime/ps5/invite.h): what the
// player is shown, which presses are the question's and which the game's, and
// the one that goes to the title's other program.
#include "runtime/kernel/kernel.h"
#include "runtime/online/service.h"
#include "runtime/ps5/invite.h"
#include "runtime/ps5/ps5.h"
#include "runtime/signin.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <optional>
#include <string>
#include <thread>

namespace
{
    class Friends final : public online::Service
    {
    public:
        bool Start() override { return true; }
        uint64_t LocalId() override { return 1; }
        uint64_t Account() override { return 1; }
        std::string LocalName() override { return {}; }
        bool Send(uint64_t, uint16_t, uint16_t, const void*, size_t) override { return false; }
        bool Broadcast(uint16_t, uint16_t, const void*, size_t) override { return false; }
        bool Receive(uint16_t, online::Datagram&) override { return false; }
        bool Waiting(online::Invitation& out) override { if (asks) out = *asks; return asks.has_value(); }
        void Answer(uint64_t id, bool accepts) override { answered = id; accepted = accepts; asks.reset(); }
        void Take(const online::Invite& invite) override { taken = invite; }

        std::optional<online::Invitation> asks;
        std::optional<online::Invite> taken;
        uint64_t answered = 0;
        bool accepted = false;
    } g_friends;
    online::Service* g_service = nullptr;
    std::string g_left, g_started;
    int g_ui = 0;
}

online::Service* online::Started() { return g_service; }
void kernel::PostNotification(uint32_t, uint32_t on) { g_ui = int(on); }
bool ps5::process::LeaveInvite(const std::string& text) { g_left = text; return true; }
std::string ps5::process::TakeInvite() { return std::exchange(g_left, {}); }
void ps5::process::ChangeTo(const char* xex, bool) { g_started = xex; assert(!g_left.empty()); }

int main()
{
    using namespace ps5::invite;
    constexpr uint16_t kChord = signin::kGuide | 0x0030, kA = 0x1000, kB = 0x2000;
    const auto press = [](uint16_t b) { const bool taken = Input(0, b); Input(0, 0); return taken; };
    screen::Image image;
    const auto banner = [] {
        std::this_thread::sleep_for(std::chrono::milliseconds(210));
        return Banner(2160) != nullptr;
    };

    // No service, and nobody asking: every press is the game's or the menu's.
    assert(!press(kChord) && !banner());
    g_service = &g_friends;
    assert(!press(kChord) && !press(kA) && !banner());

    online::Invitation one;
    one.id = 7;
    one.name = "a_friend\x01 of a long name";
    one.program = online::Program::Campaign;          // this test is that program
    one.invite.inviter = 0x123456789ABCull;
    for (size_t i = 0; i < sizeof one.invite.session; i++) one.invite.session[i] = uint8_t(i * 5 + 3);
    g_friends.asks = one;
    // While it waits the game keeps every button.
    assert(banner() == screen::Drawn());
    for (const uint16_t b : { kA, kB, uint16_t(0x0010), uint16_t(0x0020), uint16_t(0x8000) }) assert(!press(b));
    assert(!g_friends.answered && !Picture(2160, image));
    // The two buttons open it, and the ones held meanwhile answer nothing.
    assert(!Input(0, kA) && Input(0, kA | kChord) && g_ui == 1 && Input(0, kA) && Input(0, 0));
    assert(!g_friends.answered && Picture(2160, image) == screen::Drawn() && !banner());
    assert(Input(1, kA) && !g_friends.answered && Input(1, 0));   // the first controller's to answer
    // Put off, and still there.
    assert(press(kChord) && g_ui == 0 && !g_friends.answered && !Picture(2160, image));
    assert(press(kChord));
    // The press that answers is not the game's, until it is let go of.
    assert(Input(0, kA) && g_friends.answered == 7 && g_friends.accepted && g_ui == 0 && Input(0, kA) && !Input(0, 0) && !Input(0, kA) && !Input(0, 0));
    assert(!banner() && !press(kChord) && g_started.empty());

    g_friends.asks = one;
    assert(press(kChord) && press(kB) && !g_friends.accepted && !g_friends.asks);

    // In the middle at first, then along the top; not over another screen,
    // whose time does not count.
    {
        auto at = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        const auto run = [&](int tenths) {
            const screen::Image* shown = nullptr;
            while (tenths-- > 0) shown = Banner(2160, at += std::chrono::milliseconds(100));
            return shown;
        };
        assert(!run(3));
        g_friends.asks = one;
        const screen::Image* shown = run(50);
        assert(!shown == !screen::Drawn() && (!shown || (Top(2160, 370, false) == 895 && shown->width > 1400)));
        assert(screen::Claim(screen::Which::Debug) && !run(300));
        screen::Release(screen::Which::Debug);
        shown = run(40);
        assert(!shown || Top(2160, 370, false) == 895);
        shown = run(30);
        assert(!shown || (Top(2160, 370, false) == 40 && shown->height < 180));
        assert(!shown || Top(2160, 370, true) == 40);
        ++one.id;                                          // asked again: the middle
        g_friends.asks = one;
        shown = run(3);
        assert(!shown || Top(2160, 370, false) == 895);
        for (const uint32_t window : { 1080u, 1440u, 2160u })       // above the sights
            assert(!shown || (Top(window, window / 6, true) + int32_t(window / 6) < int32_t(window * 2 / 5) &&
                              Top(window, window / 6, true) > int32_t(window / 54 + window / 13)));
        one.id = 7;
        g_friends.asks.reset();
        run(3);
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }

    // Withdrawn while it is open: nothing to answer, and it shuts.
    g_friends.answered = 0;
    g_friends.asks = one;
    assert(press(kChord));
    g_friends.asks.reset();
    assert(press(kA) && !g_friends.answered && g_ui == 0 && !press(kA));

    // To the other program: that one is started, with the invitation left for
    // it. Nothing is accepted here.
    one.program = online::Program::Multiplayer;
    g_friends.asks = one;
    press(kChord);
    assert(Picture(2160, image) == screen::Drawn());
    press(kA);
    assert(g_started == "default_mp.xex" && g_friends.answered == 7 && !g_friends.accepted && !g_left.empty());
    g_left.clear();                                        // the other program takes it up
    // From a copy that does not say which, it is taken here.
    one.program = online::Program::Unknown;
    g_friends.asks = one;
    press(kChord); press(kA);
    assert(g_friends.accepted);

    // As the other program reads it.
    const int64_t now = std::time(nullptr);
    online::Invite read;
    const std::string text = Written(one.invite, now);
    assert(Read(text, now + 60, read) && read.inviter == one.invite.inviter && read.fromInvite &&
           !std::memcmp(read.session, one.invite.session, sizeof read.session));
    assert(!Read(text, now + 1000, read) && !Read(text, now - 5, read) && !Read("", now, read) && !Read(text + "0", now, read));
    for (size_t size = 0; size < text.size(); size++) assert(!Read(text.substr(0, size), now, read));
    std::string spoilt = text;
    spoilt.back() = 'g';
    assert(!Read(spoilt, now, read));
    g_left = text;
    Begin();
    assert(g_friends.taken && g_friends.taken->inviter == one.invite.inviter && g_left.empty());
    g_friends.taken.reset();
    Begin();
    assert(!g_friends.taken);
    g_left = text;
    g_service = nullptr;
    Begin();
    std::puts("ps5 invitations: ok");
}
