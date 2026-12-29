#include "install.h"
#include "crypto.h"
#include "xex.h"
#include "next_title.h"
#include "spawn.h"
#include "../log.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <atomic>
#include <chrono>
#include <thread>
#include <mutex>
#include <algorithm>

#ifdef MW2_PS5
#include "../ps5/ps5.h"
#endif

namespace fs = std::filesystem;

// The executable this build was recompiled from, by its SHA-256, which CMake
// reads from mw2/ at configure time. Any other -- another region, another
// version -- has other code at other addresses, so it is not run.
namespace
{
#ifdef WAW_TITLE_MP
    constexpr const char* kXex = "default_mp.xex";
    constexpr const char* kSha256 = MW2_XEX_SHA256_MP;
#else
    constexpr const char* kXex = "default.xex";
    constexpr const char* kSha256 = MW2_XEX_SHA256_SP;
#endif
    constexpr const char* kGameFolder = "game";
    std::filesystem::path g_gameFolder = "game";
    constexpr const char* kLauncher = "mw2-launcher";

    // Paths as UTF-8, which SDL and the log take, whatever the system's code page.
    std::string Utf8(const fs::path& path)
    {
        const auto text = path.u8string();
        return std::string(text.begin(), text.end());
    }

    fs::path ExecutableFolder()
    {
        std::error_code ec;
        return fs::read_symlink("/proc/self/exe", ec).parent_path();
    }

    void ShowError(const std::string& text)
    {
        LOGE("%s", text.c_str());
        std::fprintf(stderr, "%s\n", text.c_str());
    }

    // The launcher beside this executable, left running on its own.
    bool StartLauncher(const std::vector<std::string>& arguments = {})
    {
        (void)arguments;
        return false;
    }

    constexpr bool kBlackOps3 = false;

    constexpr const char* kLaunchDataVariable = "MW2_LAUNCH_DATA";
    bool g_playerStart = false;
    std::string g_nextTitle;

    enum class Installed { Yes, No, Unreadable };

    // The title's image from game/, if the executable there is the one this
    // build was made from.
    Installed LoadInstalled(std::vector<uint8_t>& image, std::vector<uint8_t>& xexHeader, std::string& error)
    {
        const fs::path path = fs::path(g_gameFolder) / kXex;
        std::vector<uint8_t> file;
        {
            std::ifstream in(path, std::ios::binary);
            file.assign(std::istreambuf_iterator<char>(in), {});
        }
        if (file.empty()) return Installed::No;
        install::crypto::Sha256 hash;
        hash.Update(file.data(), file.size());
        if (hash.FinalHex() != kSha256) return Installed::No;
#if defined(MW2_UPDATE_MADE_EXECUTABLE)
        if (!ApplyTitleUpdate(file, xexHeader, image, g_gameFolder, error)) return Installed::Unreadable;
#else
        if (!install::xex::Header(file, xexHeader, error) || !install::xex::Image(file, image, error))
        {
            error = Utf8(path) + ": " + error;
            return Installed::Unreadable;
        }
#endif
        return Installed::Yes;
    }

}

bool install::PlayerStart(int argc, char**)
{
    return argc == 1;
}

fs::path install::Folder(int argc, char** argv)
{
    return PlayerStart(argc, argv) ? ExecutableFolder() : fs::path();
}

bool install::Prepare(int, char**, Launch& launch, int& exitCode)
{
    exitCode = 1;
    g_playerStart = true;
    // Everything a player's copy keeps -- game/, saves/ -- is beside the executable.
    std::error_code ec;
    if (const fs::path folder = ExecutableFolder(); !folder.empty()) fs::current_path(folder, ec);
    // ...unless the launcher put the game files on another drive (INSTALL
    // LOCATION): same file it wrote, beside this program too.
    if (const fs::path at = InstallLocation(ExecutableFolder()); !at.empty())
        SetGameFolder(at / kGameFolder);

    std::string error;
    switch (LoadInstalled(launch.image, launch.xexHeader, error))
    {
    case Installed::Yes:
        launch.gameRoot = g_gameFolder;
        return true;
    case Installed::Unreadable:
        ShowError(error);
        return false;
    case Installed::No:
        break;
    }
    // Not installed, or installed for another version of this build: both are
    // the launcher's to put right.
    if (StartLauncher()) { exitCode = 0; return false; }
    ShowError(std::string("The game is not installed here, and ") + kLauncher +
              " is not beside this program to install it.");
    return false;
}

bool install::LoadImageFile(const fs::path& path, std::vector<uint8_t>& image, std::vector<uint8_t>& xexHeader)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) { LOGE("cannot open image %s", Utf8(path).c_str()); return false; }
    std::vector<uint8_t> file(std::istreambuf_iterator<char>(in), {});
    if (file.size() >= 4 && std::memcmp(file.data(), "XEX2", 4) == 0)
    {
        std::string error;
#if defined(MW2_UPDATE_MADE_EXECUTABLE)
        // The disc's executable, in its game folder: the update is applied.
        // One that is the update's already is taken as it is.
        crypto::Sha256 hash;
        hash.Update(file.data(), file.size());
        if (hash.FinalHex() == kSha256)
        {
            if (ApplyTitleUpdate(file, xexHeader, image, fs::absolute(path).parent_path(), error)) return true;
            LOGE("%s: %s", Utf8(path).c_str(), error.c_str());
            return false;
        }
        if (!xex::Header(file, xexHeader, error) || !xex::Image(file, image, error) || !IsUpdateImage(image, error))
#else
        if (!xex::Header(file, xexHeader, error) || !xex::Image(file, image, error))
#endif
        {
            LOGE("%s: %s", Utf8(path).c_str(), error.c_str());
            return false;
        }
        return true;
    }
    xexHeader.clear();
    image = std::move(file);
    return true;
}

void install::SetGameFolder(const fs::path& folder)
{
    g_gameFolder = folder;
    LOGI("install: the game folder is %s", Utf8(fs::absolute(folder)).c_str());
}

const fs::path& install::GameFolder() { return g_gameFolder; }

bool install::Installed()
{
    std::error_code ec;
    return fs::is_regular_file(g_gameFolder / kXex, ec);
}

void install::CancelInstall()
{
}

bool install::InstallFrom(const fs::path& from, std::string& error, Report report, void* user, bool link)
{
    (void)link;
    error = "Not implemented on desktop";
    return false;
}

bool install::InstallLanguagesFrom(const fs::path& from, std::string& error, Report report, void* user)
{
    (void)from; (void)report; (void)user;
    error = "This game has no language folders to copy.";
    return false;
}

uint64_t install::CopiedFiles(const fs::path& from, bool remove)
{
    uint64_t bytes = 0;
    (void)from; (void)remove;
    return bytes;
}

std::vector<uint8_t>& install::LaunchData()
{
    static std::vector<uint8_t> data = [] {
        std::vector<uint8_t> bytes;
        const char* hex = std::getenv(kLaunchDataVariable);
        for (; hex && hex[0] && hex[1]; hex += 2)
        {
            unsigned value = 0;
            if (std::sscanf(hex, "%2x", &value) != 1) return std::vector<uint8_t>{};
            bytes.push_back(uint8_t(value));
        }
        return bytes;
    }();
    return data;
}

bool install::CompileShaders(const std::string& device, const std::string& why)
{
    // The launcher names the device it compiled for in the game it starts
    // after a pass (launcher/main.cpp).
    const char* compiledFor = std::getenv("MW2_SHADERS_COMPILED_FOR");
    if (compiledFor && device == compiledFor)
    {
        ShowError("The shaders the launcher has just compiled do not fit this game: " + why +
                  "\n\nThe game starts anyway, and compiles shaders as it meets them, which stutters. "
                  "Please report this (REPORT A BUG in the launcher).");
        return false;
    }
    LOGI("shaders: %s The launcher compiles them for device %s, then starts the game.", why.c_str(), device.c_str());
#ifdef WAW_TITLE_MP
    const char* title = "multiplayer";
#else
    const char* title = "campaign";
#endif
    if (StartLauncher({ "--play", title, "--device", device })) return true;
    ShowError(why + "\n\n" + kLauncher + " is not beside this program to compile them. The game starts anyway, "
              "and compiles shaders as it meets them, which stutters.");
    return false;
}

void install::SetNextTitle(const std::string& xex) { g_nextTitle = xex; }

#ifdef MW2_PS5
namespace
{
    // The launch data as it crosses to the next program: hexadecimal text.
    std::string LaunchDataHex()
    {
        std::string hex;
        for (const uint8_t byte : install::LaunchData())
        {
            char text[3];
            std::snprintf(text, sizeof(text), "%02x", byte);
            hex += text;
        }
        return hex;
    }
}
#endif

void install::StartNextTitle()
{
    if (g_nextTitle.empty()) return;
    const char* program = ProgramFor(g_nextTitle, kBlackOps3);
    if (!program) { LOGE("the title asked for %s, which is not one of its executables", g_nextTitle.c_str()); return; }
#if defined(MW2_PS5)
    // One caller waits here for the shell to change the programs; the
    // shutdown's own deadline (main.cpp) is not to ask it a second time.
    static std::atomic<bool> asked{ false };
    if (asked.exchange(true)) for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
    ps5::process::StartOther(g_nextTitle.c_str(), LaunchDataHex());
#else
    // A development run was given its image and game folder by hand, and
    // nothing says where the other title's are.
    if (!g_playerStart)
    {
        LOGW("the title asked for %s: start that build yourself, a development run does not", g_nextTitle.c_str());
        return;
    }
    LOGE("this build cannot start %s", program);
#endif
}
