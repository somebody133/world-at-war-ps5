// How a title begins and ends on the console (ps5.h).
#ifdef MW2_PS5
#include "ps5.h"
#include "old_logs.h"
#include "password.h"
#include "router.h"
#include "debug_menu.h"
#include "../crash.h"
#include "../install/install.h"
#include "../log.h"
#include "../online/host_relay.h"
#include "../online/service.h"

#include <ps5platform/fp.h>
#include <ps5platform/klog.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#ifdef __FreeBSD__
#include <fcntl.h>
#include <sys/param.h>
#include <sys/mount.h>
// The only one of its kind that the console gives an ordinary title.
extern "C" int _fstatfs(int file, struct statfs* out);
#endif
#include <sys/stat.h>
#include <unistd.h>

extern "C"
{
    int sceSystemServiceHideSplashScreen(void);
    int sceKernelSendNotificationRequest(int device, void* request, size_t size, int blocking);
    int sceSystemServiceLoadExec(const char* path, const char* const* argv);
    int sceUserServiceInitialize(const void* params);
    int sceUserServiceGetInitialUser(int32_t* user);
    int sceUserServiceGetUserName(int32_t user, char* name, size_t size);
}

#ifndef MW2_PS5_BUILD
#define MW2_PS5_BUILD "unnamed"
#endif

namespace
{
    constexpr const char* kLog = "/app0/waw-log.txt";
    constexpr const char* kSettings = "/app0/waw-settings.txt";
    constexpr const char* kDisc = "/app0/game/disc.iso";
    constexpr const char* kLaunch = "/app0/waw-launch.txt";     // what one program leaves the other
    constexpr const char* kInvite = "/app0/waw-invite.txt";     // an invitation one leaves the other
    // What compiled this title on the console, where that is how it was made.
    constexpr const char* kBuilder = "/app0/builder.bin";

    // The log in the title's folder, where a file copier finds it after the
    // run, whatever the run came to: a line is the system's as soon as it is
    // written. A title may not dup2, so it is the stream that is replaced.
    bool OpenLog()
    {
        ps5::logs::Rotate("/app0");
        std::FILE* file = std::fopen(kLog, "w");
        if (!file) return false;
        std::setvbuf(file, nullptr, _IOLBF, 1 << 14);
        stderr = file;
        return true;
    }

    // MW2_NAME=value, a line each; # starts a remark (docs/switches.md).
    int ReadSettings()
    {
        std::FILE* file = std::fopen(kSettings, "r");
        if (!file) return 0;
        int count = 0;
        char line[512];
        while (std::fgets(line, sizeof line, file))
        {
            line[std::strcspn(line, "\r\n")] = 0;
            char* value = std::strchr(line, '=');
            if (std::strncmp(line, "MW2_", 4) != 0 || !value) continue;
            *value++ = 0;
            if (setenv(line, value, 1) == 0) count++;
            // A log is shown to others, and these are nobody else's.
            const bool told = !std::strstr(line, "PASSWORD") && !std::strstr(line, "FRIEND") && !std::strstr(line, "SERVER") && !std::strstr(line, "NAME");
            if (!told) mw2log::Hide(value);
            LOGI("ps5: %s=%s", line, told || !*value ? value : "(not shown)");
        }
        std::fclose(file);
        return count;
    }
}

namespace
{
    // What the program before this one left it, read once: a start from the
    // home screen after it is a fresh one.
    void ReadLaunchData()
    {
        std::FILE* file = std::fopen(kLaunch, "r");
        if (!file) return;
        std::string hex;
        char part[512];
        while (const size_t got = std::fread(part, 1, sizeof part, file)) hex.append(part, got);
        std::fclose(file);
        std::remove(kLaunch);
        if (!hex.empty()) setenv("MW2_LAUNCH_DATA", hex.c_str(), 1);
        LOGI("ps5: started by the title itself, which left %zu bytes", hex.size() / 2);
    }

    // The name the others see is the console's for whoever started the title,
    // which is their PSN name where the account has one, and nothing else: the
    // settings are the player's to edit, and a name an earlier build kept there
    // goes. Read at every start, so that it follows the user. Where the console
    // says nothing it is the profile's (signin.cpp).
    void NamePlayer()
    {
        const bool kept = std::getenv("MW2_NAME") != nullptr;
        unsetenv("MW2_NAME");
        if (kept)
        {
            const bool gone = ps5::process::KeepSettings({ { "MW2_NAME", "" } });
            LOGI("ps5: a name in the settings is not used%s", gone ? " and was taken out" : "");
        }
        sceUserServiceInitialize(nullptr);      // the controllers' start does it again, to no harm
        int32_t user = -1;
        char name[64] = {};
        const int found = sceUserServiceGetInitialUser(&user);
        const int read = found >= 0 ? sceUserServiceGetUserName(user, name, 17) : -1;
        name[sizeof name - 1] = 0;
        std::string plain;
        for (const char* c = name; read >= 0 && *c && plain.size() < 15; c++)   // the title's names end there
            if (*c > 32 && *c < 127) plain += *c;
        LOGI("ps5: the console's name for the player: %s (%08X, %08X)", plain.empty() ? "none" : "read", unsigned(found), unsigned(read));
        mw2log::Hide(plain);
        if (!plain.empty()) setenv("MW2_NAME", plain.c_str(), 1);
    }

    // What playing with others needs and the settings file left out.
    void ReadyForPlayers()
    {
        NamePlayer();
        // Three ways to play: hosting for friends, joining one, or nobody. What
        // an earlier version had besides (a public relay, the home network) is
        // the last of them, and no server is ever one the player did not type.
        unsetenv("MW2_SERVER");
        std::string chosen = std::getenv("MW2_NETWORK") ? std::getenv("MW2_NETWORK") : "";
        if (chosen != "host" && chosen != "join")
        {
            if (!chosen.empty() && chosen != "none")
            {
                const bool kept = ps5::process::KeepSettings({ { "MW2_NETWORK", "none" } });
                LOGI("ps5: playing with others by \"%s\" is no longer there; it is off%s", chosen.c_str(), kept ? "" : ", and the settings file could not be written");
            }
            chosen = "none";
        }
        // One an earlier build made is made again: it was short, and guessable
        // from the clock. One the player typed is his.
        if (const char* had = std::getenv("MW2_HOST_PASSWORD"); had && ps5::OldPassword(had))
        {
            const std::string made = ps5::NewPassword();
            if (ps5::process::KeepSettings({ { "MW2_HOST_PASSWORD", made.c_str() } }))
            {
                mw2log::Hide(made);
                setenv("MW2_HOST_PASSWORD", made.c_str(), 1);
                LOGI("ps5: a new password for hosting; the old one no longer works");
            }
        }
        // The debug menu's two private ways are the server's: a relay of this
        // console's own, or a friend's. The menu goes by what was chosen.
        setenv("MW2_ONLINE_PLAY", chosen.c_str(), 1);
        const char* friends = std::getenv("MW2_FRIEND");
        const char* password = std::getenv(chosen == "host" ? "MW2_HOST_PASSWORD" : "MW2_FRIEND_PASSWORD");
        if (chosen == "host" || (chosen == "join" && friends && *friends))
        {
            setenv("MW2_NETWORK", "server", 1);
            if (chosen == "host") setenv("MW2_HOST", "1", 1);
            else setenv("MW2_SERVER", friends, 1);
            if (password) setenv("MW2_SERVER_PASSWORD", password, 1);
        }
        else
        {
            if (chosen == "join") LOGW("ps5: a friend's game was chosen and no address given; nobody it is");
#ifdef WAW_TITLE_MP
            // The multiplayer ends a match with nobody signed in on a network,
            // so it is on one with nobody else (online/lan.cpp).
            setenv("MW2_NETWORK", "lan", 1);
            setenv("MW2_LAN_ALONE", "1", 1);
#else
            setenv("MW2_NETWORK", "none", 1);
#endif
        }
#ifdef WAW_TITLE_MP
        setenv("MW2_BOTS", "7", 0);
#endif
    }
}

void ps5::process::Begin()
{
    ps5_fp_ieee();
    // What a run here has unless the settings file says otherwise. Before the
    // first line of the log, which decides whether lines carry the time.
    setenv("MW2_LOG_TIME", "1", 0);
    setenv("MW2_SCALE", "3", 0);
    // Guns and the rest are earned, as the game has it (docs/unlocks.md).
    setenv("MW2_UNLOCK_ALL", "0", 0);
    // The console's own way for an event's set (kernel/objects.cpp): without
    // it a thread that has not run before the reset sleeps on.
    setenv("MW2_SET_LETS_GO", "1", 0);
    const bool logged = OpenLog();
    const int captured = logged ? 0 : ps5_klog_capture_stderr("[waw] ");
    // The shell's splash covers the title's frames until it is dismissed.
    const int splash = sceSystemServiceHideSplashScreen();
    LOGI("ps5: build " MW2_PS5_BUILD ", this run began at %s", TimeNow().c_str());
    LOGI("ps5: log file %d, kernel log %d; the splash away: %d", logged, captured, splash);
    struct stat disc{};
    if (stat(kDisc, &disc) == 0) setenv("MW2_DISC_IMAGE", kDisc, 0);
    LOGI("ps5: %d settings read, disc image %lld bytes", ReadSettings(), (long long)disc.st_size);
    ps5::menu::SettleResolution();
    ReadLaunchData();
    ReadyForPlayers();
}

std::string ps5::process::TimeNow()
{
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
    char text[32] = "";
    if (gmtime_r(&now, &utc)) std::strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S UTC", &utc);
    return text;
}

bool ps5::process::KeepSettings(std::initializer_list<std::pair<const char*, const char*>> settings)
{
    std::string text;
    if (std::FILE* file = std::fopen(kSettings, "r"))
    {
        char part[512];
        while (const size_t got = std::fread(part, 1, sizeof part, file)) text.append(part, got);
        const bool failed = std::ferror(file);
        std::fclose(file);
        if (failed) return false;
    }
    // There and not to be read: written now, it would lose all it has.
    else if (struct stat found{}; stat(kSettings, &found) == 0) return false;
    for (const auto& [name, value] : settings) text = ps5::menu::WithSetting(text, name, value);
    // Whole or not at all: a file cut short would lose what was in it.
    const std::string made = std::string(kSettings) + ".new";
    std::FILE* file = std::fopen(made.c_str(), "w");
    if (!file) return false;
    const bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    if (std::fclose(file) != 0 || !written) { std::remove(made.c_str()); return false; }
    return std::rename(made.c_str(), kSettings) == 0;
}

// Starts `program` in this one's place. Comes back only when it could not.
static void Replace(const char* program)
{
    // The image is the caller's to name; the arguments are none.
    const char* const arguments[] = { nullptr };
    ps5::router::Close();
    ps5::display::Restore();
    LOGI("ps5: starting %s", program);
    std::fflush(nullptr);
    const int result = sceSystemServiceLoadExec(program, arguments);
    // Taken, the call returns, and the shell puts the other in this process's
    // place in its own time. Ending here meanwhile would call it off.
    for (int tenths = 0; result >= 0 && tenths < 300; tenths++) usleep(100000);
    LOGE("ps5: %s did not start (%08X)", program, unsigned(result));
}

static std::atomic<bool> g_builderNext{ false };

// The way the title's own change of program goes (XamLoaderLaunchTitle): the
// run shuts down first, the graphics with it, and the last step of that is
// StartOther. Asking the shell while everything still runs is not known
// to work: a player's game closed and did not come back.
void ps5::process::ChangeTo(const char* xex, bool keepsLaunchData)
{
    if (!keepsLaunchData) install::LaunchData().clear();
    install::SetNextTitle(xex);
    crash::RequestExit("the player asked for another start");
}

void ps5::process::StartOther(const char* xex, const std::string& launchData)
{
    if (g_builderNext) { Replace(kBuilder); return; }
    const bool multiplayer = std::strcmp(xex, "default_mp.xex") == 0;
    const char* program = multiplayer ? "/app0/multiplayer.bin" : "/app0/eboot.bin";
    struct stat found{};
    if (stat(program, &found) != 0) { LOGE("ps5: %s is not in the title's folder", program); return; }
    if (std::FILE* file = std::fopen(kLaunch, "w"))
    {
        std::fwrite(launchData.data(), 1, launchData.size(), file);
        std::fclose(file);
    }
    Replace(program);
    std::remove(kLaunch);
}

bool ps5::process::Reached() { return online::HostedRelay().Reached(); }

bool ps5::process::HasBuilder()
{
    struct stat found{};
    return stat(kBuilder, &found) == 0;
}

std::string ps5::process::Folder()
{
    std::string id;
    if (std::FILE* file = std::fopen("/app0/sce_sys/param.json", "r"))
    {
        char text[8192];
        const std::string all(text, std::fread(text, 1, sizeof text, file));
        std::fclose(file);
        const size_t name = all.find("\"titleId\""), from = name == all.npos ? name : all.find('"', all.find(':', name));
        if (from != all.npos) id = all.substr(from + 1, all.find('"', from + 1) - from - 1);
    }
    if (id.empty()) return "/app0";
#ifdef __FreeBSD__
    // Room to spare: the console's own idea of the structure is what counts.
    alignas(struct statfs) static char room[sizeof(struct statfs) + 4096];
    auto* mount = reinterpret_cast<struct statfs*>(room);
    const int folder = open("/app0", O_RDONLY | O_DIRECTORY);
    const int result = folder < 0 ? -1 : _fstatfs(folder, mount);
    if (folder >= 0) close(folder);
    const std::string from = result == 0 ? std::string(mount->f_mntfromname, strnlen(mount->f_mntfromname, sizeof mount->f_mntfromname)) : "";
    if ((from.starts_with("/data/") || from.starts_with("/mnt/")) && from.ends_with("/" + id)) return from;
#endif
    return "/data/homebrew/" + id;
}

bool ps5::process::LeaveInvite(const std::string& text)
{
    std::FILE* file = std::fopen(kInvite, "w");
    if (!file) return false;
    const bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    return std::fclose(file) == 0 && written;
}

std::string ps5::process::TakeInvite()
{
    std::FILE* file = std::fopen(kInvite, "r");
    if (!file) return {};
    char text[512];
    const size_t got = std::fread(text, 1, sizeof text, file);
    std::fclose(file);
    std::remove(kInvite);
    return std::string(text, got);
}

void ps5::process::Restart()
{
#ifdef WAW_TITLE_MP
    ChangeTo("default_mp.xex", true);
#else
    ChangeTo("default.xex", true);
#endif
}

bool ps5::process::HostPassword(const std::string& password) { return online::HostedRelay().SetPassword(password); }

void ps5::process::StartBuilder()
{
    g_builderNext = true;
    ChangeTo("default.xex", false);
}

void ps5::process::Tell(const std::string& text)
{
    struct { char unused[45]; char message[3075]; } request{};
    std::snprintf(request.message, sizeof request.message, "%s", text.c_str());
    sceKernelSendNotificationRequest(0, &request, sizeof request, 0);
}

void ps5::process::End(int status)
{
    ps5::router::Close();
    ps5::display::Restore();
    LOGI("ps5: asking the shell to close the title (status %d)", status);
    std::fflush(nullptr);
    sceSystemServiceLoadExec("exit", nullptr);
    for (;;) usleep(100000);
}

// The runtime ends a run from many places. The link has --wrap=exit and
// --wrap=_exit (cmake/ps5.cmake), so each of them comes here, and the start-up
// code calls the third when main returns.
extern "C"
{
    [[noreturn]] void __wrap_exit(int status) { ps5::process::End(status); }
    [[noreturn]] void __wrap__exit(int status) { ps5::process::End(status); }
    void catchReturnFromMain(int status) { ps5::process::End(status); }

    // libc has these and no module gives them to a title, whose import of one
    // is null: the link binds the names to these (--defsym).
    int waw_isatty(int) { errno = ENOTTY; return 0; }
    long waw_pathconf(const char*, int) { errno = EINVAL; return -1; }
}
#endif  // MW2_PS5
