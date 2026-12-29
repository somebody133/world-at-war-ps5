// The PlayStation 5's debug menu and frame counter (runtime/ps5/debug_menu.h):
// what opens and shuts it, what it keeps, and the settings file's text.
#include "runtime/ps5/address.h"
#include "runtime/ps5/debug_menu.h"
#include "runtime/ps5/frame_gen.h"
#include "runtime/online/answer.h"
#include "runtime/ps5/keyboard.h"
#include "runtime/ps5/password.h"
#include "runtime/ps5/ps5.h"
#include "runtime/ps5/router.h"
#include "runtime/ps5/voice.h"
#include "runtime/signin.h"
#include "runtime/kernel/kernel.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <atomic>
#include <cassert>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <map>
#include <set>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
    std::map<std::string, std::string> g_kept;
    int g_ui = 0, g_ended = 0, g_rebuilt = 0, g_restarted = 0;
    std::string g_hosted;                // the running relay's password, where there is one
    bool g_builder = false;
    int g_takes120 = 1;
}
int ps5::display::Takes120() { return g_takes120; }
bool ps5::display::Doubles() { return false; }

void kernel::PostNotification(uint32_t, uint32_t on) { g_ui = int(on); }
bool ps5::process::KeepSettings(std::initializer_list<std::pair<const char*, const char*>> settings)
{
    for (const auto& [name, value] : settings) g_kept[name] = value;
    return true;
}
extern "C" int sysctl(const int*, unsigned, void*, size_t*, const void*, size_t) { return -1; }
// The question itself goes nowhere here.
static std::atomic<int> g_lookups{ 0 };
bool ps5::Lookup(const std::string&, uint32_t&) { g_lookups++; return false; }
bool ps5::process::HasBuilder() { return g_builder; }
std::string ps5::process::Folder() { return "/data/homebrew/PPSA99241"; }
void ps5::process::StartBuilder() { g_rebuilt++; }
void ps5::process::Restart() { g_restarted++; }
std::string ps5::process::TimeNow() { return "now"; }
bool ps5::process::Reached() { return false; }
bool ps5::process::HostPassword(const std::string& password) { return !g_hosted.empty() && (g_hosted = password, true); }
void ps5::process::End(int) { g_ended++; std::printf("the menu ended the title\n"); std::exit(0); }

// Voice chat's choices, without its devices (ps5_voice_test).
namespace ps5::voice
{
    bool g_on = false, g_tv = false;
    uint32_t g_volume = 100, g_others = 0;
    Test g_test = Test::Idle;
    Microphone g_state = Microphone::Closed;
    bool On() { return g_on; }
    void SetOn(bool on) { g_on = on; }
    uint32_t Volume() { return g_volume; }
    void SetVolume(uint32_t percent) { g_volume = percent; }
    bool OnTv() { return g_tv; }
    void SetOnTv(bool tv) { g_tv = tv; }
    Microphone State() { return g_state; }
    uint32_t Others() { return g_others; }
    void StartTest() { g_test = Test::Recording; }
    Test Testing() { return g_test; }
}

// A run that has begun to play with friends, in a process of its own: the menu
// asks for what is running once.
static void Playing(const char* way, void (*body)())
{
    std::fflush(nullptr);
    const pid_t child = fork();
    if (!child)
    {
        setenv("MW2_ONLINE_PLAY", way, 1);
        setenv("MW2_HOST_PASSWORD", "sesame", 1);
        setenv("MW2_FRIEND_PASSWORD", "barley", 1);
        if (!std::strcmp(way, "join")) setenv("MW2_FRIEND", "192.0.2.7", 1);
        body();
        _exit(0);
    }
    int status = -1;
    assert(child > 0 && waitpid(child, &status, 0) == child && status == 0);
}

static void Press(uint16_t button) { ps5::menu::Input(0, button); ps5::menu::Input(0, 0); }

// Types a q after what is there and accepts it.
static void TypeOne()
{
    for (const uint16_t button : { 0x0000, 0x1000, 0x0000, 0x0010, 0x0000 }) ps5::keyboard::Input(0, button);
    ps5::menu::Input(0, 0);
}

static void Hosting()
{
    g_hosted = "sesame";
    online::LastAnswer() = online::ServerSaid::Joined;
    Press(signin::kGuide | 0x0030);
    Press(2); Press(2); Press(0x1000);
    screen::Image image;
    Press(2);
    ps5::menu::Picture(2160, image);
    Press(0x1000);                             // a page of its own
    ps5::menu::Picture(2160, image);
    Press(0x1000);                             // shows both
    ps5::menu::Picture(2160, image);
    Press(2);
    ps5::menu::Picture(2160, image);
    Press(0x1000);
    TypeOne();
    // The relay has it at once, and so have the settings.
    assert(g_hosted != "sesame" && g_hosted == g_kept["MW2_HOST_PASSWORD"]);
}

// Another way of playing is asked about too, on leaving the page or the menu.
static void ChangesWay()
{
    Press(signin::kGuide | 0x0030);
    Press(2); Press(2); Press(0x1000);
    Press(0x2000);                             // nothing changed
    screen::Image image;
    Press(0x1000); Press(8);                   // Off to Host for friends
    assert(g_kept["MW2_NETWORK"] == "host");
    Press(signin::kGuide | 0x0030);
    assert(ps5::menu::Picture(2160, image) == screen::Drawn() && g_ui == 1);
    Press(0x1000); Press(0x2000);              // too soon to have been read
    assert(!g_restarted && g_ui == 1);
    usleep(1600000);
    Press(0x2000);
    assert(!g_restarted && g_ui == 0);
    Press(signin::kGuide | 0x0030);
    Press(2); Press(2); Press(0x1000);
    Press(8);                                  // Join a friend: no address to join yet
    Press(0x2000); Press(0x2000);
    assert(!g_restarted && g_ui == 0);
}

// What an older version saved and this one has no more is Off.
static void OldWays()
{
    Press(signin::kGuide | 0x0030);
    Press(2); Press(2); Press(0x1000);
    Press(8);
    assert(g_kept["MW2_NETWORK"] == "host");
    Press(4);
    assert(g_kept["MW2_NETWORK"] == "none");
}

static void Joining()
{
    online::LastAnswer() = online::ServerSaid::WrongPassword;
    Press(signin::kGuide | 0x0030);
    screen::Image image;
    ps5::menu::Picture(2160, image);
    Press(2); Press(2); Press(0x1000);         // to the line that is wrong
    ps5::menu::Picture(2160, image);
    Press(0x1000);                             // shows it
    ps5::menu::Picture(2160, image);
    Press(0x1000);
    TypeOne();
    assert(g_kept["MW2_FRIEND_PASSWORD"].size() > 6 && !g_kept.count("MW2_HOST_PASSWORD"));
    ps5::menu::Picture(2160, image);
    Press(0x2000);                             // leaves the page: restart?
    assert(!g_restarted && ps5::menu::Picture(2160, image) == screen::Drawn());
    usleep(1600000);
    Press(0x1000);
    assert(g_restarted == 1 && !ps5::menu::Picture(2160, image));
}

// A start with these settings, its first frame shown nine seconds ago.
static void Start(const char* scale, const char* lines, const char* before, const char* tried, const char* render = "")
{
    setenv("MW2_SCALE", scale, 1);
    setenv("MW2_PICTURE_LINES", lines, 1);
    setenv("MW2_RESOLUTION_BEFORE", before, 1);
    setenv("MW2_RESOLUTION_TRIED", tried, 1);
    setenv("MW2_RENDER", render, 1);
    ps5::menu::SettleResolution();
    ps5::menu::FrameShown(std::chrono::steady_clock::now() - std::chrono::seconds(9));
}
static std::string Now(const char* name) { const char* value = std::getenv(name); return value ? value : ""; }

// The question is there, and hears nothing for its first second and a half.
static void Asked()
{
    screen::Image image;
    assert(ps5::menu::Input(0, 0) && ps5::menu::Picture(2160, image) == screen::Drawn());
    Press(0x1000);
    Press(signin::kGuide | 0x0030);
    assert(!g_restarted && g_kept["MW2_RESOLUTION_BEFORE"] == "4K" && g_kept["MW2_RESOLUTION_TRIED"] == "1");
    usleep(1600000);
    Press(0x2000);
    Press(0x1000);                             // and neither is picked
    Press(signin::kGuide | 0x0030);
    assert(!g_restarted && g_kept["MW2_RESOLUTION_BEFORE"] == "4K");
    assert(ps5::menu::Picture(2160, image) == screen::Drawn());
}
static void Kept()
{
    Start("2", "1080", "4K", "");
    Asked();
    Press(1); Press(0x1000);
    assert(!g_restarted && g_kept["MW2_SCALE"] == "2" && g_kept["MW2_PICTURE_LINES"] == "1080" && g_kept["MW2_RESOLUTION_BEFORE"].empty() && g_kept["MW2_RESOLUTION_TRIED"].empty());
    assert(!ps5::menu::Input(0, 0));           // asked once
}
static void WentBack()
{
    Start("2", "", "4K", "");
    Asked();
    Press(2); Press(2); Press(0x1000);
    assert(g_restarted == 1 && g_kept["MW2_SCALE"] == "3" && g_kept["MW2_RESOLUTION_BEFORE"].empty() && g_kept["MW2_RESOLUTION_TRIED"].empty());
}
static void HadNoYes()
{
    Start("2", "1080", "4K", "1");
    assert(Now("MW2_SCALE") == "3" && Now("MW2_PICTURE_LINES").empty() && g_kept["MW2_SCALE"] == "3" && g_kept["MW2_RESOLUTION_BEFORE"].empty());
    assert(!ps5::menu::Input(0, 0));
    Press(signin::kGuide | 0x0030);
    screen::Image image;
    ps5::menu::Picture(2160, image);
}
static void OldSetting()
{
    Start("2", "", "", "", "960x540");
    assert(Now("MW2_RENDER").empty() && Now("MW2_SCALE") == "2" && Now("MW2_PICTURE_LINES") == "1080");
    assert(g_kept["MW2_RENDER"].empty() && g_kept["MW2_PICTURE_LINES"] == "1080" && g_kept["MW2_RESOLUTION_BEFORE"] == "4K" && g_kept["MW2_RESOLUTION_TRIED"] == "1");
}
static void NothingNew()
{
    Start("2", "", "", "");
    assert(g_kept.empty() && !ps5::menu::Input(0, 0));
}

// Frame generation, on the fifth row, a page of its own.
static void MakesFrames()
{
    const auto open = [] { Press(signin::kGuide | 0x0030); for (int i = 0; i < 4; i++) Press(2); Press(0x1000); };
    screen::Image image;
    open();
    Press(8); Press(4); Press(0x1000);         // to the side, and the one in use: nothing
    assert(!g_kept.count("MW2_FRAME_GEN") && !g_restarted);
    Press(2);
    assert(ps5::menu::Picture(2160, image) == screen::Drawn() && !g_kept.count("MW2_FRAME_GEN"));
    Press(0x1000);                             // AMD: the question, at once
    assert(g_kept["MW2_FRAME_GEN"] == "amd" && ps5::menu::Picture(2160, image) == screen::Drawn());
    Press(0x1000);                             // too soon to have been read
    assert(!g_restarted);
    usleep(1600000);
    Press(0x2000);                             // later, and back at its row
    assert(!g_restarted && g_ui == 1);
    Press(0x1000);                             // the page, at the one saved
    Press(2); Press(0x1000);                   // Lossless Scaling, asked about where its file is there
    assert(g_kept["MW2_FRAME_GEN"] == "lossless" && ps5::menu::Picture(2160, image) == screen::Drawn());
    if (ps5::frame_gen::HasLossless()) { usleep(1600000); Press(0x2000); Press(0x1000); }
    Press(1); Press(1); Press(0x1000);
    assert(g_kept["MW2_FRAME_GEN"].empty());   // off, as this run is: nothing to ask
    Press(0x2000); Press(0x2000);
    assert(g_ui == 0);
    // A screen without 120 Hz: it says so, and there is nothing to restart for.
    g_takes120 = 0;
    open();
    Press(2); Press(0x1000);
    assert(g_kept["MW2_FRAME_GEN"] == "amd");
    ps5::menu::Picture(2160, image);
    Press(0x2000); Press(0x2000);
    assert(g_ui == 0 && !g_restarted);
    g_takes120 = 1;
    open();
    Press(0x1000);                             // the one saved, asked for again
    usleep(1600000);
    Press(0x1000);
    assert(g_restarted == 1);
}

int main()
{
    Playing("none", MakesFrames);
    for (const auto body : { Kept, WentBack, HadNoYes, OldSetting, NothingNew }) Playing("none", body);
    Playing("host", Hosting);
    Playing("join", Joining);
    Playing("none", ChangesWay);
    Playing("lan", OldWays);
    Playing("server", OldWays);
    using namespace ps5::menu;
    constexpr uint16_t kChord = signin::kGuide | 0x0030, kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kA = 0x1000, kB = 0x2000;
    auto press = [](uint16_t b) { const bool taken = Input(0, b); Input(0, 0); return taken; };

    // The settings file.
    assert(WithSetting("", "MW2_SCALE", "3") == "MW2_SCALE=3\n");
    assert(WithSetting("# mine\nMW2_SCALE=3\nMW2_SCALE_X=1", "MW2_SCALE", "2") == "# mine\nMW2_SCALE=2\nMW2_SCALE_X=1\n");
    assert(WithSetting("MW2_RENDER=960x540\nA=1\n", "MW2_RENDER", "") == "A=1\n");
    assert(WithSetting("MW2_SCALE=1\nMW2_SCALE=2\n", "MW2_SCALE", "3") == "MW2_SCALE=3\n");

    setenv("MW2_SCALE", "3", 1);
    setenv("MW2_UNLOCK_ALL", "0", 1);
    screen::Image image;
    // One of the two buttons is the title's.
    assert(!Input(0, 0x0010) && !Input(0, 0x0020) && !Input(0, 0));
    assert(!Picture(2160, image));
    // The second controller does not open it, and is held while it is open.
    assert(!Input(1, kChord) && !Input(1, 0));
    assert(Input(0, kChord) && g_ui == 1);
    assert(Input(0, kChord) && Input(0, 0) && Input(1, kA));
    assert(Input(1, 0) && Picture(2160, image) == screen::Drawn());

    // The counter, on the first line.
    assert(!Counter(2160));
    press(kRight); press(kLeft);                   // to the side changes nothing
    press(kA);                                     // its page, at Off
    press(kRight); press(kA);
    assert(!g_kept.count("MW2_SHOW_FPS"));
    press(kDown); press(kA);
    assert(g_kept["MW2_SHOW_FPS"] == "1" && Picture(2160, image) == screen::Drawn());
    press(kB);
    auto now = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    Counter(2160, now);
    for (int i = 0; i < 30; i++) FrameShown();
    const screen::Image* counter = Counter(2160, now + std::chrono::milliseconds(500));
    assert(!counter == !screen::Drawn());
    if (counter) screen::Dump("counter", *counter);

    // The resolution, on the second: its page opens at the one in use.
    const auto later = [&] { assert(g_ui == 1 && Picture(2160, image) == screen::Drawn()); usleep(1600000); press(kB); assert(!g_restarted && g_ui == 1); };
    press(kDown); press(kRight); press(kA); press(kA);
    assert(!g_kept.count("MW2_SCALE"));
    press(kUp);
    assert(!g_kept.count("MW2_SCALE"));            // only looked at
    press(kUp); press(kA);
    assert(g_kept["MW2_SCALE"] == "2" && g_kept["MW2_PICTURE_LINES"] == "1080" && g_kept["MW2_RENDER"].empty());
    assert(g_kept["MW2_RESOLUTION_BEFORE"] == "4K" && g_kept["MW2_RESOLUTION_TRIED"].empty());
    later();
    press(kA); press(kDown); press(kA);
    assert(g_kept["MW2_SCALE"] == "2" && g_kept["MW2_PICTURE_LINES"].empty() && g_kept["MW2_RESOLUTION_BEFORE"] == "4K");
    later();
    press(kA); press(kDown); press(kA);            // this run's: nothing to ask
    assert(g_kept["MW2_SCALE"] == "3" && g_kept["MW2_PICTURE_LINES"].empty() && g_kept["MW2_RESOLUTION_BEFORE"].empty());
    Picture(1080, image);
    press(kB);
    assert(g_ui == 1);

    // A server's answer with the address in it (RFC 5769's, cut short).
    const uint8_t id[12] = { 0xb7, 0xe7, 0xa7, 0x01, 0xbc, 0x34, 0xd6, 0x86, 0xfa, 0x87, 0xdf, 0xae };
    uint8_t answer[32] = { 1, 1, 0, 12, 0x21, 0x12, 0xa4, 0x42, 0xb7, 0xe7, 0xa7, 0x01, 0xbc, 0x34, 0xd6, 0x86, 0xfa, 0x87, 0xdf, 0xae,
                           0, 0x20, 0, 8, 0, 1, 0xa1, 0x47, 0xe1, 0x12, 0xa6, 0x43 };
    const uint8_t expected[4] = { 192, 0, 2, 1 };
    const uint32_t address = ps5::address::InAnswer(answer, sizeof answer, id);
    assert(!std::memcmp(&address, expected, 4));
    for (size_t size = 0; size < sizeof answer; size++) assert(!ps5::address::InAnswer(answer, size, id));
    answer[23] = 200;
    assert(!ps5::address::InAnswer(answer, sizeof answer, id));
    answer[8] ^= 1;
    assert(!ps5::address::InAnswer(answer, sizeof answer, id));

    // Online play, on the third, is a page of its own. A press to the side does
    // not open it, and it makes a password the first time.
    press(kDown); press(kRight);
    assert(g_kept["MW2_HOST_PASSWORD"].empty());
    press(kA);
    const std::string password = g_kept["MW2_HOST_PASSWORD"];
    assert(password.size() == 10 && !ps5::OldPassword(password));
    assert(ps5::OldPassword("abc2def3") && !ps5::OldPassword("abc1def3") && !ps5::OldPassword("Abc2def3") && !ps5::OldPassword("sesame"));
    std::set<std::string> made;
    std::map<char, int> letters;
    for (int i = 0; i < 20000; i++)
    {
        const std::string one = ps5::NewPassword();
        int kinds = 0;
        for (const char c : one)
        {
            kinds |= std::isdigit(uint8_t(c)) ? 1 : std::islower(uint8_t(c)) ? 2 : std::isupper(uint8_t(c)) ? 4 : 8;
            letters[c]++;
            assert(std::strchr("1234567890qwertyuiopasdfghjkl'zxcvbnm-_.!@#$%&*()+QWERTYUIOPASDFGHJKL\"ZXCVBNM:?/", c));
        }
        assert(one.size() == 10 && kinds == 15 && made.insert(one).second);
    }
    for (const auto& [c, count] : letters) assert(count > 1500);
    // Off as the run is, then the ways to play in turn. Each has its own rows:
    // so many downs, and the first is there again.
    const std::map<std::string, int> rows = { { "none", 3 }, { "host", 5 }, { "join", 3 } };
    for (const char* way : { "host", "join", "none", "host" })
    {
        press(kRight);
        assert(g_kept["MW2_NETWORK"] == way);
        for (int i = 0; i < rows.at(way); i++) press(kDown);
    }
    Picture(2160, image);
    // Nobody is asked for the address until the player wants to see it.
    press(kDown); press(kA);
    Picture(2160, image);
    assert(g_lookups == 0);
    press(kA);
    while (ps5::address::Now().looking) std::this_thread::yield();
    assert(g_lookups == 2 && ps5::address::Now().internet.empty());
    Picture(2160, image);

    // What is typed: the menu gives way to the keyboard, which gives the text
    // back and leaves the player where he was in the menu.
    const auto key = [](uint16_t b) { const bool taken = ps5::keyboard::Input(0, b); ps5::keyboard::Input(0, 0); return taken; };
    const auto type = [&](const char* setting) {
        assert(Input(0, kA) && !Picture(2160, image) && g_ui == 1);
        assert(ps5::keyboard::Input(0, kA) && ps5::keyboard::Input(0, 0));    // the press that opened it types nothing
        for (int i = 0; i < 10; i++) key(0x4000);                             // empty, whatever it had
        key(kA); key(kRight); key(kA);
        assert(ps5::keyboard::Input(0, 0x0010) && g_ui == 1);
        assert(ps5::keyboard::Input(0, 0x0010) && !ps5::keyboard::Input(0, 0) && !key(kA));
        assert(Input(0, 0) && Picture(2160, image) == screen::Drawn());
        return g_kept[setting];
    };
    press(kDown);
    assert(type("MW2_HOST_PASSWORD").size() == 2);
    press(kB);                                     // back to the same row
    // The router is the player's to have asked, and nothing hosts here.
    press(kDown); press(kRight);
    assert(g_kept["MW2_OPEN_PORT"] == "1" && ps5::router::On() && ps5::router::Now().state == ps5::router::State::Off);
    press(kA);
    assert(g_kept["MW2_OPEN_PORT"] == "1");
    press(kLeft);
    assert(g_kept["MW2_OPEN_PORT"] == "0" && !ps5::router::On());
    // The bots, at the end; then what a friend's game needs.
    press(1); press(1); press(1);
    press(kLeft);
    assert(g_kept["MW2_BOTS"] == "0");
    press(kA);
    assert(g_kept["MW2_BOTS"] == "0");
    press(kRight);
    assert(g_kept["MW2_BOTS"] == "7");
    press(kDown); press(kRight);
    assert(g_kept["MW2_NETWORK"] == "join");
    press(kDown); press(kA);
    assert(type("MW2_FRIEND").size() == 2);        // nothing there yet: typed at once
    press(kDown);
    assert(type("MW2_FRIEND_PASSWORD") == "qw");   // no capital of its own
    press(kA);                                     // now it is to be shown first
    assert(ps5::menu::Picture(2160, image) == screen::Drawn());
    assert(type("MW2_FRIEND_PASSWORD") == "qw");
    press(kB);                                     // both are there: restart?
    assert(Picture(2160, image) == screen::Drawn());
    usleep(1600000);
    press(kDown); press(kB);                       // later, and not asked again
    press(kA); press(kB);
    assert(g_restarted == 0);
    // Voice chat, on a page of its own: every choice holds at once.
    press(kDown); press(kRight); press(kA);
    press(kA);
    assert(!ps5::voice::g_on);
    press(kRight);
    assert(ps5::voice::g_on && g_kept["MW2_VOICE"] == "1");
    Picture(2160, image);
    const uint64_t drawn = image.version;
    ps5::voice::g_others = 2;                      // told without a press
    assert(!screen::Drawn() || (Picture(2160, image) && image.version != drawn));
    press(kDown); press(kRight);
    assert(ps5::voice::g_tv && g_kept["MW2_VOICE_TV"] == "1");
    press(kLeft);
    assert(!ps5::voice::g_tv);
    press(kDown); press(kRight);
    assert(ps5::voice::g_volume == 125 && g_kept["MW2_VOICE_VOLUME"] == "125");
    for (int i = 0; i < 5; i++) press(kLeft);
    assert(ps5::voice::g_volume == 300);
    press(kDown); press(kRight);
    assert(ps5::voice::g_test == ps5::voice::Test::Idle);
    press(kA);
    assert(ps5::voice::g_test == ps5::voice::Test::Recording && Picture(2160, image) == screen::Drawn());
    // Back to the first page, a page at a time.
    press(kB); press(kB);
    press(kChord);
    // Left without a word, and with no more letters than asked for.
    bool done = true;
    std::string typed;
    const auto ask = [&] { return ps5::keyboard::Open({ 0, "", "ab\xc3", 3, true, [&](bool d, const std::string& s) { done = d; typed = s; } }); };
    assert(ask() && !ask());
    screen::Image keys;
    assert(ps5::keyboard::Picture(2160, keys) == screen::Drawn());
    key(0); key(kA); key(kA);
    assert(key(kB) && !done && typed == "abq");
    press(kChord);

    // Shut with B: the press is not the title's until it is let go of.
    assert(Input(0, kB) && g_ui == 0 && Input(0, kB));
    assert(!Input(0, 0) && !Input(0, kB) && !Input(0, 0));
    // And with the two buttons again.
    assert(press(kChord) && press(kChord) && g_ui == 0 && !Picture(2160, image));

    // Everything unlocked, which the next start has.
    press(kChord);
    for (int i = 0; i < 3; i++) press(kDown);
    press(kRight);
    assert(!g_kept.count("MW2_UNLOCK_ALL"));
    press(kA); press(kDown); press(kA);
    assert(g_kept["MW2_UNLOCK_ALL"] == "1");
    later();
    press(kA); press(kUp); press(kA);
    assert(g_kept["MW2_UNLOCK_ALL"] == "0" && g_ui == 1);
    press(kChord);

    // A game its builder is beside can be built again, once asked twice. The
    // builder that did not start leaves the menu as it was.
    g_builder = true;
    press(kChord);
    for (int i = 0; i < 5; i++) press(kDown);
    press(kA);
    assert(g_rebuilt == 0 && Picture(2160, image) == screen::Drawn());
    press(kA);
    assert(g_rebuilt == 1 && g_ended == 0);
    press(kA); press(kB); press(kB);
    assert(g_rebuilt == 1 && g_ui == 0);
    g_builder = false;

    // Without one the line is not there: the way down goes round the five.
    press(kChord);
    const std::string was = g_kept["MW2_SHOW_FPS"];
    for (int i = 0; i < 5; i++) press(kDown);
    press(kA); press(kUp); press(kA);
    assert(g_rebuilt == 1 && g_kept["MW2_SHOW_FPS"] != was && Picture(2160, image) == screen::Drawn());
    press(kChord);
    assert(!g_restarted && !g_ended && g_ui == 0);

    // Another resolution, and the restart it asks for.
    press(kChord);
    press(kDown); press(kA); press(kUp); press(kA);
    press(kChord);                                 // too soon to answer it
    assert(!g_restarted && Picture(2160, image) == screen::Drawn());
    usleep(1600000);
    press(kA);
    assert(g_ui == 0 && g_restarted == 1);
}
