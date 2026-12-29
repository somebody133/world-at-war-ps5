// The debug menu and the frame counter (debug_menu.h).
#ifdef MW2_PS5
#include "debug_menu.h"
#include "address.h"
#include "frame_gen.h"
#include "keyboard.h"
#include "password.h"
#include "router.h"
#include "../online/answer.h"
#include "ps5.h"
#include "voice.h"
#include "../waw_lobby.h"
#include "../env.h"
#include "../log.h"
#include "../signin.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

namespace
{
    using Clock = std::chrono::steady_clock;
    constexpr uint32_t kUsers = 4;
    constexpr uint16_t kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kA = 0x1000, kB = 0x2000;

    // The title draws a 1280x720 frame, MW2_SCALE times larger. There is no
    // whole number of times that makes 1080 lines of it, so there the finished
    // picture is made that size (presenter.cpp, MW2_PICTURE_LINES).
    struct Resolution { const char* name; const char* scale; const char* lines; };
    constexpr Resolution kResolutions[] = {
        { "1080p", "2", "1080" }, { "1440p", "2", "" }, { "4K", "3", "" },
    };
    constexpr int kResolutionCount = int(std::size(kResolutions));

    // Who the multiplayer, Cooperative and Nazi Zombies meet (docs/multiplayer.md).
    struct Network { const char* name; const char* value; const char* now; const char* says; };
    constexpr Network kNetworks[] = {
        { "Host for friends", "host", "hosting for friends", "Friends join you." },
        { "Join a friend", "join", "a friend's game", "You join your friend." },
        { "Off", "none", "no network", "No other players." },
    };
    constexpr int kNetworkCount = int(std::size(kNetworks));

    // The menu's pages, and what is on each.
    enum Page { kMain, kOnlinePage, kVoicePage, kYoursPage, kFriendsPage, kRestartPage, kTrialPage,
                kCounterPage, kSizePage, kUnlockPage, kFramePage };       // one choice each, a row for each answer
    enum TrialItem { kKeep, kGoBack, kTrialItems };
    enum Item { kCounter, kResolution, kOnline, kUnlock, kFrames, kRebuild, kItems };
    enum OnlineItem { kNetwork, kYours, kRouter, kFriends, kVoice, kBots, kOnlineItems };
    enum PairItem { kAddress, kPassword, kPairItems };       // yours, and your friend's
    enum VoiceItem { kVoiceOn, kVoiceFrom, kVoiceVolume, kVoiceTest, kVoiceItems };

    std::mutex g_lock;
    std::atomic<bool> g_open{ false };
    std::atomic<uint64_t> g_version{ 1 };
    int g_focus = 0;
    Page g_page = kMain;
    std::string g_friendsSaid;           // the same of Online play's
    std::string g_said;                  // the voice page's last line, as last drawn
    bool g_confirming = false;
    bool g_builder = false;              // whether there is one to build again with
    int g_running = -1, g_chosen = -1;   // this run's resolution, and the next one's
    int g_runningNetwork = 0, g_chosenNetwork = 0;
    // What is typed, as the next start has it, and whether any is not this run's.
    std::string g_password, g_friend, g_friendPassword;
    bool g_typed = false;
    // Whom this run plays with (Whom), and whom the player already said "later"
    // to; and where the question's "later" goes.
    std::string g_runningWhom, g_later;
    enum Reason { kForFriends, kForSize, kForFrames, kForUnlock };
    Reason g_reason = kForFriends;       // what the restart asked about is for
    // Frame generation, the next start's. What the console and the disk say
    // is looked at as its page is opened.
    ps5::frame_gen::Maker g_frames = ps5::frame_gen::Maker::Off;
    bool g_slowScreen = false, g_hasDll = false;
    std::string g_framesSaid;            // the page's last line, as last drawn
    Page g_afterPage = kMain;
    int g_afterFocus = 0;
    bool g_afterShuts = false;
    bool g_bots = false;                 // in the matches this copy hosts
    bool g_unlocked = false, g_unlocks = false;   // everything unlocked: this run, and the next
    // Addresses and passwords are hidden until the player shows them: a screen
    // that is recorded or streamed is other people's to see.
    bool g_shows = false;
    ps5::address::Seen g_drawn;          // the address as last drawn
    uint16_t g_held[kUsers]{};
    bool g_swallow[kUsers]{};

    std::atomic<int> g_counterOn{ -1 };   // -1: the settings have not been asked

    bool CounterOn()
    {
        int on = g_counterOn.load(std::memory_order_relaxed);
        if (on < 0) g_counterOn.store(on = env::Flag("MW2_SHOW_FPS"), std::memory_order_relaxed);
        return on != 0;
    }

    int RunningResolution()
    {
        const char* scale = env::Text("MW2_SCALE");
        const char* lines = env::Text("MW2_PICTURE_LINES");
        for (int i = 0; i < kResolutionCount; i++)
            if (std::string(scale ? scale : "") == kResolutions[i].scale &&
                std::string(lines ? lines : "") == kResolutions[i].lines)
                return i;
        return kResolutionCount - 1;
    }

    // The resolution on trial (SettleResolution): the one the player last said
    // yes to, or -1 with none on trial; when it is asked about, and until when.
    constexpr auto kAskAfter = std::chrono::seconds(8), kAskFor = std::chrono::seconds(30);
    // One box for every page and question, as tall as the most rows need, with
    // the line of help and the buttons where they always are: nothing jumps
    // on the way from one to another.
    constexpr int kMostRows = 6;
    constexpr float kNote = 88 + kMostRows * 36, kTall = kNote + 68;
    constexpr auto kDeafFor = std::chrono::milliseconds(1500);
    int g_before = -1;
    bool g_asked = false;
    Clock::time_point g_askedAt{}, g_offeredAt{};        // the question, and a restart
    std::string g_notKept;                   // the one this start went back from
    std::atomic<int64_t> g_firstShown{ 0 };  // when the title's first frame was

    int Named(const char* name)
    {
        for (int i = 0; name && i < kResolutionCount; i++) if (std::string(name) == kResolutions[i].name) return i;
        return -1;
    }

    bool KeepResolution(int which, int before, bool tried)
    {
        const Resolution& r = kResolutions[which];
        return ps5::process::KeepSettings({ { "MW2_SCALE", r.scale }, { "MW2_PICTURE_LINES", r.lines }, { "MW2_RENDER", "" },
                                            { "MW2_RESOLUTION_BEFORE", before < 0 ? "" : kResolutions[before].name },
                                            { "MW2_RESOLUTION_TRIED", tried ? "1" : "" } });
    }

    int RunningNetwork()
    {
        const char* value = env::Text("MW2_ONLINE_PLAY");
        if (!value) value = env::Text("MW2_NETWORK");
        for (int i = 0; i < kNetworkCount; i++)
            if (value && std::string(value) == kNetworks[i].value) return i;
        return kNetworkCount - 1;
    }

    // In somebody else's match the bots are his, whatever is chosen here.
    bool Visits()
    {
#ifdef WAW_TITLE_MP
        return waw::MatchNow() == waw::Match::Visits;
#else
        return false;
#endif
    }
    bool Hosts()
    {
#ifdef WAW_TITLE_MP
        return waw::MatchNow() == waw::Match::Hosts;
#else
        return false;
#endif
    }

    bool Chosen(const char* way) { return std::string(kNetworks[g_chosenNetwork].value) == way; }

    std::string Shown(const std::string& text) { return text.empty() ? "None" : text.size() > 20 ? text.substr(0, 19) + ".." : text; }

    // The way of playing the next start has, with the friend's game where that
    // is it. Empty while there is not enough to join him.
    std::string Whom()
    {
        const std::string way = kNetworks[g_chosenNetwork].value;
        if (way != "join") return way;
        return g_friend.empty() || g_friendPassword.empty() ? "" : way + "\n" + g_friend + "\n" + g_friendPassword;
    }

    // Asks for a restart where who is played with is not this run's any more.
    // Once for each choice. `page` and `focus` are where the player was going.
    bool AskRestartLocked(Page page, int focus, bool shuts)
    {
        const std::string whom = Whom();
        if (whom.empty() || whom == g_runningWhom || whom == g_later) return false;
        g_page = kRestartPage;
        g_focus = 0;
        g_afterPage = page;
        g_afterFocus = focus;
        g_afterShuts = shuts;
        g_reason = kForFriends;
        g_offeredAt = Clock::now();
        LOGI("debug menu: asks to restart, for %s", kNetworks[g_chosenNetwork].value);
        return true;
    }

    // And for a choice that the next start has, right as it is picked. Later
    // goes back to the first page, where its row says what is saved.
    void AskForLocked(Reason reason, int row)
    {
        g_page = kRestartPage;
        g_focus = 0;
        g_afterPage = kMain;
        g_afterFocus = row;
        g_afterShuts = false;
        g_reason = reason;
        g_offeredAt = Clock::now();
        LOGI("debug menu: asks to restart, for %s", reason == kForSize ? kResolutions[g_chosen].name
             : reason == kForFrames ? ps5::frame_gen::Name(g_frames) : g_unlocks ? "everything unlocked" : "nothing unlocked");
    }

    // Whether another start would change anything about frame generation, as
    // far as can be told: nothing is asked for a choice that would not.
    bool FramesMatter()
    {
        using namespace ps5::frame_gen;
        if (g_frames == Asked()) return false;
        if (g_frames == Maker::Off) return ps5::display::Doubles();
        return !g_slowScreen && (g_frames != Maker::Lossless || g_hasDll);
    }

    // What the question asks.
    std::string RestartTitle()
    {
        using ps5::frame_gen::Maker;
        switch (g_reason)
        {
        case kForSize: return std::string("Restart now to use ") + kResolutions[g_chosen].name + "?";
        case kForFrames: return g_frames == Maker::Off ? "Restart now to turn it off?" : std::string("Restart now to use ") + ps5::frame_gen::Name(g_frames) + "?";
        case kForUnlock: return g_unlocks ? "Restart now to unlock all?" : "Restart now to turn it off?";
        default: return Chosen("join") ? "Restart to join your friend" : "Restart the game?";
        }
    }

    // How `maker` stands, or why it cannot run.
    std::string FramesNow(ps5::frame_gen::Maker maker, bool& matters)
    {
        using namespace ps5::frame_gen;
        const State state = Now();
        const bool runs = maker == Asked();
        matters = maker != Maker::Off;
        if (maker == Maker::Off)
        {
            matters = g_frames == maker && !runs;
            return matters ? "Saved. The game uses it once it has restarted." : "The game shows its own 60 frames a second.";
        }
        const bool lossless = maker == Maker::Lossless;
        const std::string found = lossless ? "Lossless.dll found. " : "";
        if (g_slowScreen || (runs && state == State::NoFastScreen))
            return !lossless ? "This screen has no 120 Hz, so it can't run here."
                 : g_hasDll ? "Lossless.dll found, but this screen has no 120 Hz." : "Lossless.dll not found, and this screen has no 120 Hz.";
        if (lossless && !g_hasDll) return "Lossless.dll not found.";
        if (maker != g_frames) { matters = false; return lossless ? "Lossless.dll found." : "Needs no extra file."; }
        if (!runs) return lossless ? found + "Restart the game to use it." : "Saved. The game uses it once it has restarted.";
        if (state == State::BadDll) return "This Lossless.dll can't be used. Try another version of it.";
        if (state == State::NoDll) return "Lossless.dll was not there when the game started. Restart it.";
        if (state == State::Failed) return "It could not start on this PS5. The log says why.";
        if (state == State::Resting) return "Paused: the game was below 60. It comes back by itself.";
        matters = false;
        return found + "On: one made frame before each real one.";
    }

    void OpenLocked()
    {
        if (!screen::Claim(screen::Which::Debug)) return;
        if (g_running < 0)
        {
            g_running = g_chosen = RunningResolution();
            g_runningNetwork = g_chosenNetwork = RunningNetwork();
            const char* bots = env::Text("MW2_BOTS");
            g_bots = !bots || std::string(bots) != "0";
            const char* unlocks = env::Text("MW2_UNLOCK_ALL");
            g_unlocked = g_unlocks = !unlocks || std::string(unlocks) != "0";
            if (const char* password = env::Text("MW2_HOST_PASSWORD")) g_password = password;
            if (const char* address = env::Text("MW2_FRIEND")) g_friend = address;
            if (const char* password = env::Text("MW2_FRIEND_PASSWORD")) g_friendPassword = password;
            g_runningWhom = Whom();
            g_frames = ps5::frame_gen::Asked();
        }
        g_builder = ps5::process::HasBuilder();
        g_open = true;
        g_page = kMain;
        g_shows = false;
        g_focus = 0;
        g_confirming = false;
        g_version++;
        LOGI("debug menu: opens");
    }

    void ShutLocked()
    {
        g_open = false;
        for (uint32_t user = 0; user < kUsers; user++) g_swallow[user] = g_held[user] != 0;
        g_version++;
        screen::Release(screen::Which::Debug);
    }

    void ShowCounterLocked(bool on)
    {
        g_counterOn.store(on, std::memory_order_relaxed);
        if (!ps5::process::KeepSettings({ { "MW2_SHOW_FPS", on ? "1" : "0" } }))
            LOGW("debug menu: the settings file could not be written");
        LOGI("debug menu: the frame counter is %s", on ? "on" : "off");
    }

    void ChooseLocked(int which)
    {
        g_chosen = which;
        // The last the player said yes to is what a start that goes wrong goes back to.
        const int good = g_before >= 0 ? g_before : g_running;
        if (!KeepResolution(g_chosen, g_chosen == good ? -1 : good, false))
            LOGW("debug menu: the settings file could not be written");
        LOGI("debug menu: %s from the next start", kResolutions[g_chosen].name);
    }

    void KeepLocked(const char* setting, const std::string& value)
    {
        if (!ps5::process::KeepSettings({ { setting, value.c_str() } }))
            LOGW("debug menu: the settings file could not be written");
    }

    bool HostsNow() { return std::string(kNetworks[g_runningNetwork].value) == "host"; }
    bool JoinsNow() { return std::string(kNetworks[g_runningNetwork].value) == "join"; }
    bool WrongPassword() { return JoinsNow() && !g_typed && online::LastAnswer() == online::ServerSaid::WrongPassword; }
    bool Changed() { return g_chosen != g_running || g_chosenNetwork != g_runningNetwork || g_unlocks != g_unlocked || g_typed || g_frames != ps5::frame_gen::Asked(); }

    void ConnectLocked(int step)
    {
        g_chosenNetwork = (g_chosenNetwork + step + kNetworkCount) % kNetworkCount;
        const std::string value = kNetworks[g_chosenNetwork].value;
        KeepLocked("MW2_NETWORK", value);
        LOGI("debug menu: network %s from the next start, chosen at %s", value.c_str(), ps5::process::TimeNow().c_str());
    }

    void OnlinePageLocked()
    {
        // Hosting is never without a password, and there is one to give away
        // from the first look.
        if (g_password.empty()) KeepLocked("MW2_HOST_PASSWORD", g_password = ps5::NewPassword());
        // Where there is something to correct, that is where it is.
        const bool wrong = WrongPassword() && Chosen("join");
        g_page = wrong ? kFriendsPage : kOnlinePage;
        g_focus = wrong ? int(kPassword) : 0;
    }

    // The pages of one choice: the answers, the one the next start has and the
    // one this run has.
    struct Choice { std::vector<std::string> answers; int saved, running; };
    bool Picks() { return g_page >= kCounterPage; }
    Choice ChoiceHere()
    {
        switch (g_page)
        {
        case kCounterPage: return { { "Off", "On" }, CounterOn(), CounterOn() };
        case kUnlockPage: return { { "Off", "On" }, g_unlocks, g_unlocked };
        case kSizePage:
        {
            Choice choice{ {}, g_chosen, g_running };
            for (const Resolution& one : kResolutions) choice.answers.push_back(one.name);
            return choice;
        }
        default:
        {
            using namespace ps5::frame_gen;
            return { { Name(Maker::Off), Name(Maker::Amd), Name(Maker::Lossless) }, int(g_frames), int(Asked()) };
        }
        }
    }
    void OpenChoiceLocked(Page page)
    {
        if (page == kFramePage)
        {
            g_slowScreen = ps5::display::Takes120() == 0;
            g_hasDll = ps5::frame_gen::HasLossless();
        }
        g_page = page;
        g_focus = ChoiceHere().saved;
    }

    // What the page has a row for: Online play's are those of the way chosen.
    bool Has(int item)
    {
        if (g_page == kMain) return item != kRebuild || g_builder;
        if (g_page != kOnlinePage) return true;
        switch (item)
        {
        case kYours: case kRouter: return Chosen("host");
        case kFriends: return Chosen("join");
        case kBots: return !Chosen("join");      // the host's to have
        default: return true;
        }
    }
    // Whether the row the player is on is a setting, for left and right.
    bool Turns()
    {
        switch (g_page)
        {
        case kOnlinePage: return g_focus == kNetwork || g_focus == kRouter || (g_focus == kBots && !Visits());
        case kVoicePage: return g_focus == kVoiceOn || g_focus == kVoiceFrom || g_focus == kVoiceVolume;
        default: return false;
        }
    }
    int Items() { return Picks() ? int(ChoiceHere().answers.size()) : g_page == kTrialPage ? int(kTrialItems) : g_page == kVoicePage ? int(kVoiceItems) : g_page == kYoursPage || g_page == kFriendsPage ? int(kPairItems)
                      : g_page == kOnlinePage ? int(kOnlineItems) : int(kItems); }

    void BotsLocked()
    {
        if (Visits()) return;
        g_bots = !g_bots;
        KeepLocked("MW2_BOTS", g_bots ? "7" : "0");
#ifdef WAW_TITLE_MP
        waw::WantBots(g_bots ? 7 : 0);
#endif
        LOGI("debug menu: bots %s", g_bots ? "on" : "off");
    }

    // The keyboard takes the menu's place, and gives it back at the same line.
    void TypeLocked(const char* title, const char* setting, std::string& text, size_t most)
    {
        const Page page = g_page;
        const int focus = g_focus;
        const bool shows = g_shows;
        ShutLocked();
        ps5::keyboard::Ask ask;
        ask.title = title;
        ask.text = text;
        ask.most = most;
        ask.capital = false;
        ask.answer = [=, &text](bool done, const std::string& typed) {
            std::lock_guard lock(g_lock);
            const size_t first = typed.find_first_not_of(' '), last = typed.find_last_not_of(' ');
            if (done && first != std::string::npos)
            {
                const std::string plain = typed.substr(first, last - first + 1);
                const bool other = plain != text;
                KeepLocked(setting, text = plain);
                // The relay this run hosts takes its password now.
                const bool now = &text == &g_password && ps5::process::HostPassword(plain);
                const bool matters = &text != &g_password || HostsNow();
                g_typed = g_typed || (other && matters && !now);
                LOGI("debug menu: another %s from %s", setting, now ? "now on" : "the next start");
            }
            OpenLocked();
            g_page = page;
            g_shows = shows;
            g_focus = focus;
            g_held[0] = 0xFFFF;          // what is still held was the keyboard's
        };
        ps5::keyboard::Open(std::move(ask));
    }

    // Whether friends can get here, as far as this side can tell.
    std::string HostingNow()
    {
        using ps5::router::State;
        if (ps5::process::Reached()) return "Hosting. A friend's game has reached your PS5.";
        const auto router = ps5::router::Now();
        if (router.behind) return "There is a second router. Open UDP 3074 on both.";
        switch (router.state)
        {
        case State::Asking: return "Hosting. Asking your router to open the port.";
        case State::Open: return "Hosting. Your router's port is open.";
        case State::None: return "Your router did not answer. Open UDP 3074 by hand.";
        case State::Refused: return "Your router said no. Open UDP 3074 by hand.";
        case State::OtherDevice: return "Your router sends port 3074 to another device.";
        default: return "Hosting. No friend's game has reached you yet.";
        }
    }

    // How playing with a friend stands, in place of what is running.
    std::string FriendsNow()
    {
        if (HostsNow() && online::LastAnswer() == online::ServerSaid::Joined) return HostingNow();
        if (!JoinsNow()) return "";
        switch (online::LastAnswer())
        {
        case online::ServerSaid::WrongPassword: return "Wrong password. Capitals count: check it with your friend.";
        case online::ServerSaid::NoAnswer: return "No answer. Is your friend hosting? Check the address.";
        case online::ServerSaid::Refused: return "Refused. You both need the same version of the game.";
        case online::ServerSaid::Joined: return "Connected to your friend.";
        default: return "";
        }
    }

    // The voice page's: these hold at once, with the match going on behind.
    void VoiceLocked(int step)
    {
        using namespace ps5;
        if (g_focus == kVoiceOn)
        {
            voice::SetOn(!voice::On());
            KeepLocked("MW2_VOICE", voice::On() ? "1" : "0");
            LOGI("debug menu: voice chat %s", voice::On() ? "on" : "off");
        }
        else if (g_focus == kVoiceFrom)
        {
            voice::SetOnTv(!voice::OnTv());
            KeepLocked("MW2_VOICE_TV", voice::OnTv() ? "1" : "0");
        }
        else if (g_focus == kVoiceVolume)
        {
            // By quarters, 25 to 300, and round.
            const int quarters = std::clamp(int(voice::Volume()) / 25, 1, 12);
            voice::SetVolume(uint32_t((quarters - 1 + step + 12) % 12 + 1) * 25);
            KeepLocked("MW2_VOICE_VOLUME", std::to_string(voice::Volume()));
        }
        else voice::StartTest();
    }

    // How it stands, for the page's last line.
    std::string VoiceNow()
    {
        using namespace ps5::voice;
        if (Testing() == Test::Recording)
            return State() == Microphone::Muted ? "The microphone is muted. Press its button on the controller." : "Say something. Recording for 3 seconds.";
        if (Testing() == Test::Playing) return "This is how your friends hear you.";
        if (State() == Microphone::Refused) return "The PS5 would not open the microphone.";
        if (!On()) return "Off. When it is on, both teams hear you.";
        const uint32_t others = Others();
        if (!others) return "On. Nobody else here has voice chat on yet.";
        const std::string count = std::to_string(others) + (others == 1 ? " player" : " players");
        return State() == Microphone::Muted ? "Muted on the controller. You hear " + count + "." : "On. " + count + (others == 1 ? " hears you." : " hear you.");
    }

    // Is the picture right? Nothing of it asks twice.
    void AskLocked()
    {
        OpenLocked();
        if (!g_open) return;
        g_asked = true;
        g_askedAt = Clock::now();
        g_page = kTrialPage;
        // Neither is picked yet: a press meant for the title, or for a screen
        // that shows nothing, answers neither.
        g_focus = -1;
        LOGI("debug menu: asks whether to keep %s", kResolutions[g_running].name);
    }

    void TrialLocked()
    {
        const bool keeps = g_focus == kKeep;
        const int before = g_before;
        g_before = -1;
        ShutLocked();
        if (!KeepResolution(keeps ? g_running : before, -1, false)) LOGW("debug menu: the settings file could not be written");
        LOGI("debug menu: %s is %s", kResolutions[g_running].name, keeps ? "kept" : "not kept");
        if (keeps) return;
        g_chosen = before;
        ps5::process::Restart();
    }

    // Unanswered, the settings stay as they are: tried, with no yes.
    void ExpireLocked()
    {
        if (!g_open || g_page != kTrialPage || Clock::now() - g_askedAt < kAskFor) return;
        LOGI("debug menu: no answer; %s from the next start", kResolutions[g_before].name);
        ShutLocked();
    }

    // The two pages of an address and a password. The first press shows both,
    // and then one changes the line it is on; where there is nothing yet, it
    // is typed at once. True when the menu has gone.
    bool PairLocked()
    {
        const bool yours = g_page == kYoursPage;
        const std::string& saved = g_focus == kAddress ? g_friend : g_friendPassword;
        if (!g_shows && (yours || !saved.empty())) g_shows = true;
        else if (!yours && g_focus == kAddress) { TypeLocked("Friend's address", "MW2_FRIEND", g_friend, 40); return true; }
        else if (!yours) { TypeLocked("Friend's password", "MW2_FRIEND_PASSWORD", g_friendPassword, 20); return true; }
        else if (g_focus == kPassword) { TypeLocked("Your password", "MW2_HOST_PASSWORD", g_password, 20); return true; }
        // Nobody is asked for the address before the player wants to see it.
        if (yours && !ps5::address::Now().looking && (g_focus == kAddress || ps5::address::Now().internet.empty())) ps5::address::Look();
        return false;
    }

    // X on an answer. One this run does not have is asked about at once,
    // where another start would bring it.
    void PickLocked()
    {
        const int picked = g_focus;
        if (g_page == kCounterPage) { if (bool(picked) != CounterOn()) ShowCounterLocked(picked); }
        else if (g_page == kSizePage)
        {
            if (picked != g_chosen) ChooseLocked(picked);
            if (g_chosen != g_running) AskForLocked(kForSize, kResolution);
        }
        else if (g_page == kUnlockPage)
        {
            if (bool(picked) != g_unlocks)
            {
                g_unlocks = picked;
                KeepLocked("MW2_UNLOCK_ALL", g_unlocks ? "1" : "0");
                LOGI("debug menu: everything is %s from the next start", g_unlocks ? "unlocked" : "unlocked as it is earned");
            }
            if (g_unlocks != g_unlocked) AskForLocked(kForUnlock, kUnlock);
        }
        else
        {
            using namespace ps5::frame_gen;
            if (Maker(picked) != g_frames)
            {
                g_frames = Maker(picked);
                KeepLocked("MW2_FRAME_GEN", Value(g_frames));
                LOGI("debug menu: frame generation %s from the next start", Name(g_frames));
            }
            if (FramesMatter()) AskForLocked(kForFrames, kFrames);
        }
    }

    // True when the menu has gone.
    bool PressLocked(uint16_t pressed)
    {
        if (g_page == kTrialPage)
        {
            if (!(pressed & kA) || g_focus < 0) return false;
            TrialLocked();
            return true;
        }
        // X goes on to a page, left and right change what a row is set to,
        // and neither does the other's: a press by mistake changes nothing.
        const bool chooses = pressed & kA;
        const int step = (pressed & kLeft) ? -1 : 1;
        if (chooses == Turns()) return false;
        if (Picks()) { PickLocked(); return false; }
        if (g_page == kVoicePage) { VoiceLocked(step); return false; }
        if (g_page == kYoursPage || g_page == kFriendsPage) return PairLocked();
        if (g_page == kOnlinePage)
        {
            if (g_focus == kNetwork) { ConnectLocked(step); return false; }
            if (g_focus == kRouter)
            {
                ps5::router::SetOn(!ps5::router::On());
                KeepLocked("MW2_OPEN_PORT", ps5::router::On() ? "1" : "0");
                LOGI("debug menu: the router is %sasked for the port", ps5::router::On() ? "" : "not ");
                return false;
            }
            if (g_focus == kBots) { BotsLocked(); return false; }
            if (g_focus == kYours) { g_page = kYoursPage; g_focus = 0; }
            else if (g_focus == kFriends) { g_page = kFriendsPage; g_focus = 0; }
            else if (g_focus == kVoice) { g_page = kVoicePage; g_focus = 0; }
            return false;
        }
        if (g_focus == kCounter) OpenChoiceLocked(kCounterPage);
        else if (g_focus == kResolution) OpenChoiceLocked(kSizePage);
        else if (g_focus == kUnlock) OpenChoiceLocked(kUnlockPage);
        else if (g_focus == kOnline) OnlinePageLocked();
        else if (g_focus == kFrames) OpenChoiceLocked(kFramePage);
        else
        {
            // Asked twice: a match is lost by it.
            if (g_confirming)
            {
                LOGI("debug menu: the player builds the game again");
                ps5::process::StartBuilder();
            }
            g_confirming = !g_confirming;
        }
        return false;
    }
}

bool ps5::menu::Input(uint32_t user, uint16_t buttons)
{
    if (user >= kUsers) return false;
    std::lock_guard lock(g_lock);
    const uint16_t pressed = uint16_t(buttons & ~g_held[user]);
    g_held[user] = buttons;
    if (g_before >= 0 && !g_asked)
        if (const int64_t first = g_firstShown; first && Clock::now().time_since_epoch().count() - first > Clock::duration(kAskAfter).count())
        {
            AskLocked();
            if (g_open) return true;
        }
    ExpireLocked();
    if (!g_open)
    {
        // Not until what shut it is let go of.
        if (user == 0 && (pressed & signin::kGuide) && !g_swallow[user])
        {
            OpenLocked();
            if (g_open) return true;
        }
        if (g_swallow[user]) g_swallow[user] = buttons != 0;
        return g_swallow[user];
    }
    if (user != 0) return true;   // the first controller's; the others wait
    if (g_page == kTrialPage && (Clock::now() - g_askedAt < kDeafFor || (pressed & (signin::kGuide | kB)))) return true;
    if (g_page == kRestartPage)
    {
        if (Clock::now() - g_offeredAt < kDeafFor) return true;
        if (pressed & kA)
        {
            LOGI("debug menu: the player restarts the game");
            ShutLocked();
            ps5::process::Restart();
        }
        else if (pressed & (kB | signin::kGuide))
        {
            if (g_reason == kForFriends) g_later = Whom();
            g_page = g_afterPage;
            g_focus = g_afterFocus;
            if (g_afterShuts || (pressed & signin::kGuide)) { ShutLocked(); return true; }
        }
        if (pressed) g_version++;
        return true;
    }
    if (pressed & signin::kGuide)
    {
        const bool plays = g_page == kFriendsPage || g_page == kOnlinePage;
        g_shows = false;
        if (plays && AskRestartLocked(kMain, 0, true)) g_version++;
        else ShutLocked();
        return true;
    }
    if (pressed & (kUp | kDown))
    {
        const int items = Items();
        do g_focus = (g_focus + ((pressed & kDown) ? 1 : items - 1)) % items;
        while (!Has(g_focus));
        g_confirming = false;
    }
    else if (pressed & kB)
    {
        if (g_page == kVoicePage) { g_page = kOnlinePage; g_focus = kVoice; }
        else if (Picks())
        {
            g_focus = g_page == kCounterPage ? kCounter : g_page == kSizePage ? kResolution : g_page == kUnlockPage ? kUnlock : kFrames;
            g_page = kMain;
        }
        else if (g_page == kYoursPage || g_page == kFriendsPage)
        {
            const bool friends = g_page == kFriendsPage;
            g_shows = false;
            if (!friends || !AskRestartLocked(kOnlinePage, kFriends, false))
            {
                g_page = kOnlinePage;
                g_focus = friends ? kFriends : kYours;
            }
        }
        else if (g_page == kOnlinePage)
        {
            if (!AskRestartLocked(kMain, kOnline, false)) { g_page = kMain; g_focus = kOnline; }
        }
        else if (!g_confirming)
        {
            ShutLocked();
            return true;
        }
        g_confirming = false;
    }
    // A thumb that rolls from up or down to the side meant to move.
    else if (((pressed & kA) || ((pressed & (kLeft | kRight)) && !(buttons & (kUp | kDown)))) && PressLocked(pressed)) return true;
    if (pressed) g_version++;
    return true;
}

bool ps5::menu::Picture(uint32_t windowHeight, screen::Image& image)
{
    if (!screen::Drawn() || !g_open.load(std::memory_order_relaxed)) return false;
    std::lock_guard lock(g_lock);
    ExpireLocked();
    if (!g_open) return false;
    // The address is found while the menu is open.
    const ps5::address::Seen seen = ps5::address::Now();
    if (seen.looking != g_drawn.looking || seen.internet != g_drawn.internet) g_version++;
    g_drawn = seen;
    // So does how it stands with friends, and with the router.
    const std::string friends = FriendsNow() + (WrongPassword() ? "!" : "");
    if (friends != g_friendsSaid) { g_friendsSaid = friends; g_version++; }
    if (std::string says = g_page == kVoicePage ? VoiceNow() : ""; says != g_said)
    {
        g_said = std::move(says);
        g_version++;
    }
    bool framesMatter = false;
    if (std::string says = g_page == kFramePage ? FramesNow(ps5::frame_gen::Maker(g_focus), framesMatter) : ""; says != g_framesSaid)
    {
        g_framesSaid = std::move(says);
        g_version++;
    }
    const uint32_t height = std::max<uint32_t>(200, uint32_t(float(windowHeight) * 0.00153f * kTall)) & ~1u;
    if (g_page == kRestartPage)
    {
        const bool joins = Chosen("join");
        const uint64_t version = g_version.load();
        if (image.version == version && image.height == height) return true;
        using screen::Font;
        screen::Sheet sheet(image, height, 450, kTall, version);
        sheet.Frame(RestartTitle());
        sheet.Text(Font::Entry, 28, 80, screen::kDim, g_reason == kForFrames ? std::string("Frame generation: ") + ps5::frame_gen::Name(g_frames) + " is saved."
                                                            : g_reason == kForSize ? std::string("The new resolution is saved.")
                                                            : g_reason == kForUnlock ? std::string("Unlock everything: ") + (g_unlocks ? "On" : "Off") + " is saved."
                                                            : joins ? std::string("The address and password are saved.")
                                                            : std::string("\"") + kNetworks[g_chosenNetwork].name + "\" is saved.");
        sheet.Text(Font::Entry, 28, 108, screen::kDim, joins && g_reason == kForFriends ? "The game needs to restart to use them." : "The game needs to restart to use it.");
        sheet.Buttons(kTall - 32, { { "X", "Restart now" }, { "O", "Later" } });
        screen::Dump("debug-menu", image);
        return true;
    }
    struct Line { std::string label, value; bool turns = false; };
    std::vector<Line> lines;
    if (g_page == kTrialPage)
        lines = { { std::string("Keep ") + kResolutions[g_running].name, "" }, { std::string("Go back to ") + kResolutions[g_before].name, "" } };
    else if (g_page == kYoursPage)
        lines = { { "Address", !g_shows ? "Hidden" : seen.looking ? "Looking it up" : seen.internet.empty() ? "Not found, X to retry" : seen.internet },
                  { "Password", g_shows ? g_password : "Hidden" } };
    else if (g_page == kFriendsPage)
    {
        const auto shown = [](const std::string& text) { return g_shows || text.empty() ? Shown(text) : "Hidden"; };
        lines = { { "Address", shown(g_friend) }, { "Password", shown(g_friendPassword) } };
    }
    else if (g_page == kVoicePage)
        lines = { { "Voice chat", ps5::voice::On() ? "On" : "Off", true },
                  { "Hear friends from", ps5::voice::OnTv() ? "TV" : "Controller", true },
                  { "Friends' volume", std::to_string(ps5::voice::Volume()) + "%", true },
                  { "Hear yourself", "" } };
    else if (Picks())
    {
        const Choice choice = ChoiceHere();
        for (int i = 0; i < int(choice.answers.size()); i++)
            lines.push_back({ choice.answers[i], i == choice.saved ? i == choice.running ? "In use" : "After restart"
                                                                   : i == choice.running ? "Now" : "" });
    }
    else if (g_page == kOnlinePage)
    {
        lines = { { "Play with", kNetworks[g_chosenNetwork].name, true },
                  { "Your address and password", "" },
                  { "Open port automatically", ps5::router::On() ? "On" : "Off", true },
                  { "Friend's address and password", "" },
                  { "Voice chat", ps5::voice::On() ? "On" : "Off" },
                  { "Bots", Visits() ? "Host decides" : g_bots ? "On" : "Off", !Visits() } };
    }
    else
    {
        lines = { { "FPS counter", CounterOn() ? "On" : "Off" }, { "Screen resolution", kResolutions[g_chosen].name },
                  { "Online play", std::string(WrongPassword() ? "Wrong password" : kNetworks[g_chosenNetwork].name) },
                  { "Unlock everything", g_unlocks ? "On" : "Off" },
                  { "Frame generation", ps5::frame_gen::Name(g_frames) },
                  { g_confirming ? "Close it and build again? X again" : "Build again", "" } };
    }
    int focus = g_focus;
    for (int item = int(lines.size()); item-- > 0;)
        if (!Has(item))
        {
            lines.erase(lines.begin() + item);
            focus -= focus > item;
        }

    const uint64_t version = g_version.load();
    if (image.version == version && image.height == height) return true;

    using screen::Font;
    assert(int(lines.size()) <= kMostRows);
    screen::Sheet sheet(image, height, 450, kTall, version);
    sheet.Frame(g_page == kTrialPage ? "Is the picture right?" : g_page == kVoicePage ? "Voice chat" : g_page == kYoursPage ? "Your address and password"
                : g_page == kFriendsPage ? "Friend's address and password"
                : g_page == kOnlinePage ? "Online play" : g_page == kFramePage ? "Frame generation"
                : g_page == kCounterPage ? "FPS counter" : g_page == kSizePage ? "Screen resolution" : g_page == kUnlockPage ? "Unlock everything" : "Debug menu");
    for (int i = 0; i < int(lines.size()); i++)
    {
        const float top = 78 + float(i) * 36;
        const bool chosen = i == focus;
        if (chosen)
        {
            sheet.Fill(2, top, 448, top + 34, screen::kBar);
            sheet.Fill(2, top, 8, top + 34, screen::kAmber);
        }
        sheet.Text(Font::Entry, 28, top + 2, chosen ? screen::kWhite : screen::kDim, lines[i].label);
        const std::string value = lines[i].turns ? "<  " + lines[i].value + "  >" : lines[i].value;
        if (!value.empty())
            sheet.Text(Font::Entry, 422 - sheet.Width(Font::Entry, value), top + 2,
                       chosen ? screen::kAmber : screen::kDim, value);
    }
    if (g_page == kFramePage)
    {
        // What it is, in as many lines as it takes; under Lossless Scaling,
        // for which there is no room as well, how the player's own copy gets here.
        std::string text = "Adds an extra frame between real ones, so movement looks smoother. Great for the campaign and Zombies. "
                           "It also adds input delay, so leave it off for competitive multiplayer, where a real 60 FPS feels more responsive. ";
        std::string row;
        constexpr float kStep = 19;
        float top = 78 + 3 * 36 + 8;
        const bool steps = g_focus == int(ps5::frame_gen::Maker::Lossless);
        if (steps) text.clear();
        for (size_t space; (space = text.find(' ')) != std::string::npos; text.erase(0, space + 1))
        {
            const std::string more = row.empty() ? text.substr(0, space) : row + " " + text.substr(0, space);
            if (sheet.Width(Font::Small, more) <= 392) { row = more; continue; }
            sheet.Text(Font::Small, 29, top, screen::kWhite, row);
            top += kStep;
            row = text.substr(0, space);
        }
        sheet.Text(Font::Small, 29, top, screen::kWhite, row);
        if (steps)
        {
            top -= kStep;
            for (const std::string& step : { std::string("To use Lossless Scaling, you need your own copy from Steam."),
                                             std::string("1. In Steam: right-click it > Manage > Browse local files."),
                                             std::string("2. Copy Lossless.dll to this folder on your PS5 (make it if needed):") })
                sheet.Text(Font::Small, 29, top += kStep, screen::kDim, step);
            static const std::string folder = ps5::process::Folder() + "/lossless/";
            sheet.Text(Font::Small, 29, top += kStep, screen::kAmber, folder);
            sheet.Text(Font::Small, 29, top += kStep, screen::kDim, "3. Restart the game.");
        }
    }
    if (g_page == kTrialPage)
    {
        sheet.Text(Font::Small, 29, kNote - 28, screen::kDim, g_focus < 0 ? "Pick one with up and down, then press X." : g_focus == kKeep ? "Uses it from now on." : "Restarts the game.");
        sheet.Text(Font::Small, 29, kNote, screen::kAmber, std::string("No answer in 30 seconds: ") + kResolutions[g_before].name + " from the next start.");
        sheet.Buttons(kTall - 32, { { "X", "Select" } });
        screen::Dump("debug-menu", image);
        return true;
    }
    // One line: how it stands where the chosen row has that to tell, or what
    // the row is.
    constexpr const char* kSaved = "Saved. The game uses it once it has restarted.";
    std::string line;
    bool matters = false;
    if (g_page == kVoicePage)
    {
        const bool stands = g_focus == kVoiceOn || ps5::voice::Testing() != ps5::voice::Test::Idle;
        line = stands ? g_said : g_focus == kVoiceFrom ? "A headset plugged into the controller is used first."
             : g_focus == kVoiceVolume ? "How loud the other players are." : "Records you for 3 seconds and plays it back.";
        matters = stands;
    }
    else if (g_page == kYoursPage)
        line = !g_shows ? "Press X to show both." : g_focus == kPassword ? "Give both to your friend. X to type your own password."
             : !seen.home.empty() ? "In your home friends use " + seen.home + " instead." : "Give both to your friend.";
    else if (g_page == kFriendsPage)
    {
        const bool address = g_focus == kAddress, none = (address ? g_friend : g_friendPassword).empty();
        const bool wrong = !address && WrongPassword();
        matters = wrong || g_typed;
        line = wrong ? FriendsNow() : g_typed ? kSaved : !none && !g_shows ? "Press X to show both."
             : address ? "X to type the address your friend gave you." : "X to type the password your friend gave you.";
    }
    else if (g_page == kOnlinePage)
    {
        const std::string stands = FriendsNow();
        const bool moves = g_chosenNetwork != g_runningNetwork;
        switch (g_focus)
        {
        case kNetwork:
            line = moves ? std::string(kNetworks[g_chosenNetwork].says) + " Restart to use it." : g_typed ? kSaved
                 : !stands.empty() ? stands : kNetworks[g_chosenNetwork].says;
            matters = moves || g_typed || !stands.empty();
            break;
        case kYours: line = "What your friend needs to join you."; break;
        case kRouter:
            line = ps5::process::Reached() ? "The port is open: a friend's game has reached your PS5."
                 : ps5::router::On() ? "Your router is asked to open UDP port 3074." : "Off: open UDP port 3074 on your router yourself."; break;
        case kFriends:
            matters = g_typed || WrongPassword();
            line = g_typed ? kSaved : WrongPassword() ? stands : "What your friend gave you.";
            break;
        case kVoice: line = "Talk with the controller's microphone."; break;
        default: line = Visits() ? "The player who hosts this match decides." : Hosts() ? "A change here holds from the next match." : g_bots ? "Seven bots join the matches you host." : "Off: a match needs another player."; break;
        }
    }
    else if (g_page == kFramePage) { line = g_framesSaid; matters = framesMatter; }
    else if (g_page == kCounterPage) line = g_focus ? "Shows the frames per second on the screen." : "No counter on the screen.";
    else if (Picks() && ChoiceHere().saved != ChoiceHere().running) { line = kSaved; matters = true; }
    else if (g_page == kSizePage) line = std::string("Now: ") + kResolutions[g_running].name + ".";
    else if (g_page == kUnlockPage) line = g_focus ? "Everything is unlocked from the start." : "Guns unlock with XP. Only Find Match gives XP.";
    else if (Changed()) { line = kSaved; matters = true; }
    else if (g_focus == kUnlock && !g_unlocks) line = "Guns unlock with XP. Only Find Match gives XP.";
    else line = !g_notKept.empty() ? g_notKept + " was not kept. Now: " + kResolutions[g_running].name + "."
              : std::string("Now: ") + kResolutions[g_running].name + ", " + kNetworks[g_runningNetwork].now + ".";
    sheet.Text(Font::Small, 29, kNote, matters ? screen::kAmber : screen::kDim, line);
    // On a setting X does nothing.
    std::vector<std::pair<std::string, std::string>> hints;
    const char* does = Picks() ? "Select" : g_page == kVoicePage ? "Start" : g_page == kMain && g_focus == kRebuild ? "Select" : "Open";
    if (g_page == kFriendsPage && (g_focus == kAddress ? g_friend : g_friendPassword).empty()) does = "Enter";
    else if (g_page == kYoursPage || g_page == kFriendsPage)
        does = !g_shows ? "Show" : g_page == kYoursPage && g_focus == kAddress ? "Look again" : "Change";
    if (Turns()) hints.push_back({ "< >", "Change" });
    else if (g_page != kOnlinePage || g_focus != kBots) hints.push_back({ "X", does });
    hints.push_back({ "O", g_page == kMain ? "Close" : "Back" });
    sheet.Buttons(kTall - 32, hints);
    screen::Dump("debug-menu", image);
    return true;
}

namespace
{
    // The presenter's own.
    Clock::time_point g_since{};
    uint32_t g_count = 0, g_pictures = 0;
    double g_rate = 0, g_shownRate = 0;
    screen::Image g_counter;
    bool g_counterStale = true;
}

void ps5::menu::FrameShown(Clock::time_point now)
{
    g_count++;
    if (!g_firstShown.load(std::memory_order_relaxed)) g_firstShown = now.time_since_epoch().count();
}

void ps5::menu::PictureShown() { g_pictures++; }

void ps5::menu::SettleResolution()
{
    std::lock_guard lock(g_lock);
    const auto apply = [](int which) {
        setenv("MW2_SCALE", kResolutions[which].scale, 1);
        setenv("MW2_PICTURE_LINES", kResolutions[which].lines, 1);
    };
    int before = Named(env::Text("MW2_RESOLUTION_BEFORE"));
    bool tried = env::Flag("MW2_RESOLUTION_TRIED");
    if (const char* frame = env::Text("MW2_RENDER"); frame && std::string(frame) == "960x540")
    {
        // What 1080p was before: the title's own frame made smaller. It is on
        // trial as it is now.
        LOGI("ps5: 1080p is made another way now; the old setting goes");
        unsetenv("MW2_RENDER");
        apply(Named("1080p"));
        if (before < 0) before = Named("4K");
        tried = false;
    }
    if (before < 0) return;
    const int asked = RunningResolution();
    if (tried)
    {
        LOGI("ps5: %s had no yes from the player; %s again", kResolutions[asked].name, kResolutions[before].name);
        g_notKept = kResolutions[asked].name;
        apply(before);
        if (!KeepResolution(before, -1, false)) LOGW("ps5: the settings file could not be written");
        return;
    }
    LOGI("ps5: %s is on trial, after %s", kResolutions[asked].name, kResolutions[before].name);
    if (!KeepResolution(asked, before, true)) LOGW("ps5: the settings file could not be written");
    g_before = before;
}

const screen::Image* ps5::menu::Counter(uint32_t windowHeight, Clock::time_point now)
{
    if (!screen::Drawn()) return nullptr;
    const std::chrono::duration<double> passed = now - g_since;
    if (passed.count() >= 0.5)
    {
        // The first half second, and one after a stop longer than any frame
        // of play, is measured from now.
        g_rate = g_since == Clock::time_point{} ? 0 : double(g_count) / passed.count();
        g_shownRate = g_since == Clock::time_point{} ? 0 : double(g_pictures) / passed.count();
        g_count = g_pictures = 0;
        g_since = now;
        g_counterStale = true;
    }
    if (!CounterOn()) { g_counterStale = true; return nullptr; }
    const uint32_t height = std::max<uint32_t>(24, windowHeight / 27) & ~1u;
    if (g_counterStale || g_counter.height != height)
    {
        // With frame generation the title's own and all that are shown, and
        // who makes the extra ones while they are made.
        using namespace ps5::frame_gen;
        const State state = Now();
        const bool makes = state == State::Running, both = makes || state == State::Resting;
        const bool amd = Asked() == Maker::Amd;
        char text[64];
        if (makes) std::snprintf(text, sizeof text, "Game %.0f / Shown %.0f (%s)", g_rate, g_shownRate, amd ? "AMD" : "Lossless");
        else if (both) std::snprintf(text, sizeof text, "Game %.0f / Shown %.0f", g_rate, g_shownRate);
        else std::snprintf(text, sizeof text, "%.0f FPS", g_rate);
        const float wide = makes ? (amd ? 212.f : 240.f) : both ? 172 : 78;
        screen::Sheet sheet(g_counter, height, wide, 26, g_counter.version + 1);
        sheet.Fill(0, 0, wide, 26, screen::kBack);
        sheet.Text(screen::Font::Small, wide / 2 - sheet.Width(screen::Font::Small, text) / 2, 3, screen::kWhite, text);
        g_counterStale = false;
    }
    return &g_counter;
}

std::string ps5::menu::WithSetting(const std::string& text, const std::string& name, const std::string& value)
{
    std::string out;
    bool written = value.empty();
    for (size_t at = 0; at < text.size();)
    {
        const size_t end = std::min(text.find('\n', at), text.size());
        const std::string line = text.substr(at, end - at);
        at = end + 1;
        if (line.compare(0, name.size() + 1, name + "=") != 0) { out += line + "\n"; continue; }
        if (!written) out += name + "=" + value + "\n";
        written = true;
    }
    if (!written) out += name + "=" + value + "\n";
    return out;
}
#endif  // MW2_PS5
