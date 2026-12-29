// The player's name and number on a PS5 (runtime/signin.cpp): the name is the
// console's at every start, and the number, which saves and scores go by, is
// the same whatever he is called.
#include "runtime/kernel/kernel.h"
#include "runtime/online/service.h"
#include "runtime/screen.h"
#include "runtime/signin.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

static std::filesystem::path g_root;
namespace kernel
{
    const std::filesystem::path& SaveRoot() { return g_root; }
    void MovePlayerData(uint64_t, uint64_t) { assert(false); }
    void PostNotification(uint32_t, uint32_t) {}
}
uint64_t online::Account() { return 0; }
std::string online::WhyNotLive() { return {}; }

// The profile is read once a run, so each start is a process of its own.
static std::string Start(const char* console)
{
    if (console) setenv("MW2_NAME", console, 1); else unsetenv("MW2_NAME");
    if (const pid_t child = fork()) { int status = 0; waitpid(child, &status, 0); assert(status == 0); }
    else
    {
        const signin::Player player = signin::First();
        std::ofstream(g_root / "said") << player.id << ' ' << player.name;
        _exit(0);
    }
    std::string said;
    std::getline(std::ifstream(g_root / "said") >> std::ws, said);
    return said;
}

int main()
{
    char folder[] = "/tmp/ps5_signin_XXXXXX";
    g_root = mkdtemp(folder);
    const std::string typed = Start("Typed Name");
    const std::string id = typed.substr(0, typed.find(' '));
    assert(typed == id + " Typed Name");
    assert(Start("Psn_Name") == id + " Psn_Name");
    assert(Start("ANameOfSixteenXY") == id + " ANameOfSixteenX");
    assert(Start(nullptr) == id + " ANameOfSixteenX");      // the last the console gave
    // Never a name from the console: a number, and the same one each time.
    std::filesystem::remove(g_root / "profiles.txt");
    unsetenv("USER");
    const std::string nameless = Start(nullptr);
    assert(nameless.find(" Player") != std::string::npos && nameless.find("Player 1") == std::string::npos && Start(nullptr) == nameless);
    std::filesystem::remove_all(g_root);
}
