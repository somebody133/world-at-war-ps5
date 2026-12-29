// The PlayStation 5's controllers, sound, display and exit (runtime/ps5/), over
// stand-ins for the console's calls that answer as it does.
#include <vulkan/vulkan.h>
#include "runtime/crash.h"
#include "runtime/install/install.h"
#include "runtime/ps5/ps5.h"
#include "runtime/online/service.h"
#include "runtime/ps5/voice.h"
#include "ps5platform/fp.h"
#include "runtime/kernel/kernel.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <arpa/inet.h>
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace
{
    // ---- the pad service
    struct Sample { uint32_t buttons; uint8_t axes[6]; uint8_t a[66]; int32_t connected; uint8_t b[40]; };
    static_assert(sizeof(Sample) == 120);
    int32_t g_signedIn[4] = { 100, -1, -1, -1 };
    std::vector<Sample> g_samples[4];
    int g_opens = 0, g_closes = 0, g_rumbles = 0, g_failOpens = 0;
    uint8_t g_motors[2];

    void Push(int pad, uint32_t buttons, std::vector<uint8_t> axes = { 128, 128, 128, 128, 0, 0 }, bool connected = true)
    {
        Sample s{};
        s.buttons = buttons;
        std::copy(axes.begin(), axes.end(), s.axes);
        s.connected = connected;
        g_samples[pad].push_back(s);
    }

    // ---- the audio output
    std::mutex g_audioLock;
    std::vector<std::vector<float>> g_blocks;
    std::atomic<bool> g_hold{ false };

    // ---- the display
    std::vector<VkDisplayModePropertiesKHR> g_modes;
    VkDisplaySurfaceCreateInfoKHR g_made{};
    int g_flipRate = 0;
    std::vector<unsigned> g_outputs;    // the output modes asked for

    // ---- the resolver
    int g_pools = 0, g_resolvers = 0;

    std::jmp_buf g_ended;
}

extern "C"
{
    int __real_sceVideoOutOpen(int, int, int, const void*) { return 5; }
    int __wrap_sceVideoOutOpen(int, int, int, const void*);
    int sceVideoOutWaitVblank(int handle) { assert(handle == 5); usleep(500); return 0; }
    int sceVideoOutIsOutputSupported(int, unsigned, const void*, const void*, const void*) { return int(0x80290016); }
    int sceVideoOutConfigureOutput(int handle, unsigned mode, const void*, const void*, const void*) { assert(handle == 5); g_outputs.push_back(mode); return 0; }
    int wsi_videoout_set_flip_rate(int rate) { g_flipRate = rate; return 0; }
}

// Voice chat's (ps5_voice_test): off.
namespace ps5::voice
{
    bool On() { return false; }
    void SetOn(bool) {}
    uint32_t Volume() { return 100; }
    void SetVolume(uint32_t) {}
    bool OnTv() { return false; }
    void SetOnTv(bool) {}
    Microphone State() { return Microphone::Closed; }
    uint32_t Others() { return 0; }
    void StartTest() {}
    Test Testing() { return Test::Idle; }
    void MixInto(float*, uint32_t) {}
}
// A change of program is a shutdown first (main.cpp), which ends in StartOther.
static std::string g_nextTitle;
static int g_exits = 0;
void crash::RequestExit(const char*) { g_exits++; }
void install::SetNextTitle(const std::string& xex) { g_nextTitle = xex; }
std::vector<uint8_t>& install::LaunchData() { static std::vector<uint8_t> data{ 1, 2 }; return data; }
// The debug menu's, which this test does not open (ps5_debug_menu_test).
void kernel::PostNotification(uint32_t, uint32_t) {}

extern "C"
{
    int sysctl(const int*, unsigned, void*, size_t*, const void*, size_t) { return -1; }
    int sceUserServiceInitialize(const void*) { return 0; }
    int sceUserServiceGetInitialUser(int32_t* user) { *user = 100; return 0; }
    int sceUserServiceGetUserName(int32_t user, char* name, size_t size) { assert(user == 100 && size == 17); std::strcpy(name, "sixteen_letters_"); return 0; }
    int sceUserServiceGetLoginUserIdList(int32_t* list) { std::memcpy(list, g_signedIn, sizeof g_signedIn); return 0; }
    int sceNetInit(void) { return 0; }
    int sceNetPoolCreate(const char*, int, int) { g_pools++; return 3; }
    int sceNetResolverCreate(const char*, int pool, int) { assert(pool == 3); g_resolvers++; return 7; }
    int sceNetResolverStartNtoa(int resolver, const char* host, uint32_t* address, int, int, int)
    {
        assert(resolver == 7);
        if (std::strcmp(host, "relay.test")) return -1;
        *address = htonl(0x7F000002);
        return 0;
    }
    int sceNetResolverDestroy(int) { g_resolvers--; return 0; }
    int scePadInit(void) { return 0; }
    int scePadOpen(int32_t user, int32_t, int32_t, const void*) { if (g_failOpens) { g_failOpens--; return -1; } g_opens++; return user - 100; }
    int scePadGetHandle(int32_t, int32_t, int32_t) { return -1; }
    int scePadRead(int32_t handle, void* out, int32_t capacity)
    {
        auto& waiting = g_samples[handle];
        const int n = std::min<int>(int(waiting.size()), capacity);
        std::memcpy(out, waiting.data(), size_t(n) * sizeof(Sample));
        waiting.clear();
        return n;
    }
    int scePadClose(int32_t) { g_closes++; return 0; }
    int scePadSetVibrationMode(int32_t, int32_t mode) { assert(mode == 2); return 0; }
    int scePadSetVibration(int32_t, const void* motors) { std::memcpy(g_motors, motors, 2); g_rumbles++; return 0; }

    int sceAudioOutInit(void) { return int(0x8026000E); }
    int sceAudioOutOpen(int32_t user, int32_t, int32_t, uint32_t grain, uint32_t rate, uint32_t format)
    {
        assert(user == 0xFF && grain == 256 && rate == 48000 && format == 4);
        return 3;
    }
    int sceAudioOutOutput(int32_t port, const void* samples)
    {
        assert(port == 3);
        while (g_hold) std::this_thread::sleep_for(std::chrono::microseconds(100));
        std::this_thread::sleep_for(std::chrono::microseconds(500));
        if (!samples) return 0;
        const float* f = static_cast<const float*>(samples);
        std::lock_guard lock(g_audioLock);
        g_blocks.emplace_back(f, f + 512);
        return 0;
    }
    int sceAudioOutClose(int32_t) { return 0; }

    int sceSystemServiceHideSplashScreen(void) { return 0; }
    int sceKernelSendNotificationRequest(int, void*, size_t, int) { return 0; }
    int sceSystemServiceLoadExec(const char* path, const char* const*) { assert(!std::strcmp(path, "exit")); std::longjmp(g_ended, 1); }
    void __wrap_exit(int);

    VkResult vkEnumeratePhysicalDevices(VkInstance, uint32_t* n, VkPhysicalDevice* out)
    {
        *n = 1;
        if (out) *out = reinterpret_cast<VkPhysicalDevice>(uintptr_t(1));
        return VK_SUCCESS;
    }
    static VkResult Displays(VkPhysicalDevice, uint32_t* n, VkDisplayPropertiesKHR* out) { *n = 1; if (out) *out = {}; return VK_SUCCESS; }
    static VkResult Planes(VkPhysicalDevice, uint32_t* n, VkDisplayPlanePropertiesKHR* out) { *n = 1; if (out) *out = {}; return VK_SUCCESS; }
    static VkResult Modes(VkPhysicalDevice, VkDisplayKHR, uint32_t* n, VkDisplayModePropertiesKHR* out)
    {
        *n = uint32_t(g_modes.size());
        if (out) std::copy(g_modes.begin(), g_modes.end(), out);
        return VK_SUCCESS;
    }
    static VkResult Create(VkInstance, const VkDisplaySurfaceCreateInfoKHR* info, const VkAllocationCallbacks*, VkSurfaceKHR* out)
    {
        g_made = *info;
        *out = (VkSurfaceKHR)uintptr_t(9);
        return VK_SUCCESS;
    }
    PFN_vkVoidFunction vkGetInstanceProcAddr(VkInstance instance, const char* name)
    {
        if (!instance) return nullptr;
        const std::string n = name;
        if (n == "vkGetPhysicalDeviceDisplayPropertiesKHR") return PFN_vkVoidFunction(Displays);
        if (n == "vkGetDisplayModePropertiesKHR") return PFN_vkVoidFunction(Modes);
        if (n == "vkGetPhysicalDeviceDisplayPlanePropertiesKHR") return PFN_vkVoidFunction(Planes);
        if (n == "vkCreateDisplayPlaneSurfaceKHR") return PFN_vkVoidFunction(Create);
        return nullptr;
    }
}

namespace
{
    void Controllers()
    {
        ps5::input::Pad pad;
        // Not published yet, then there and at rest.
        g_failOpens = 1;
        assert(!ps5::input::Poll(0, pad) && !ps5::input::Poll(4, pad));
        std::this_thread::sleep_for(std::chrono::milliseconds(1050));
        Push(0, 0);
        assert(ps5::input::Poll(0, pad) && !pad.buttons && !pad.leftX && !pad.leftY && !pad.rightX && !pad.rightY);

        // Every button to its place on a 360 pad.
        const std::pair<uint32_t, uint16_t> expected[] = {
            { 0x4000, 0x1000 }, { 0x2000, 0x2000 }, { 0x8000, 0x4000 }, { 0x1000, 0x8000 },   // A B X Y
            { 0x10, 1 }, { 0x40, 2 }, { 0x80, 4 }, { 0x20, 8 }, { 0x8, 0x10 }, { 0x100000, 0x20 },
            { 0x2, 0x40 }, { 0x4, 0x80 }, { 0x400, 0x100 }, { 0x800, 0x200 } };
        for (const auto& [from, to] : expected)
        {
            Push(0, from);
            assert(ps5::input::Poll(0, pad) && pad.buttons == to);
        }
        // Sticks to the ends of their range, up positive; triggers whole.
        Push(0, 0, { 0, 0, 255, 255, 200, 255 });
        assert(ps5::input::Poll(0, pad));
        assert(pad.leftX == -32768 && pad.leftY == 32767 && pad.rightX == 32767 && pad.rightY == -32767);
        assert(pad.leftTrigger == 200 && pad.rightTrigger == 255);
        // Nothing new: the last state stands. The newest of several is it.
        assert(ps5::input::Poll(0, pad) && pad.leftTrigger == 200);
        Push(0, 0x4000); Push(0, 0x2000);
        assert(ps5::input::Poll(0, pad) && pad.buttons == 0x2000);
        // The system has the controller: connected, and at rest.
        Push(0, 0x80004000u, { 0, 0, 0, 0, 255, 255 });
        assert(ps5::input::Poll(0, pad) && !pad.buttons && !pad.leftX && !pad.leftTrigger);
        Push(0, 0, { 128, 128, 128, 128, 0, 0 }, false);
        assert(!ps5::input::Poll(0, pad) && !ps5::input::Connected(0));

        ps5::input::Rumble(0, 0xFFFF, 0x8000);
        ps5::input::Rumble(0, 0xFFFF, 0x8000);
        assert(g_rumbles == 1 && g_motors[0] == 0xFF && g_motors[1] == 0x80);

        // A second player signs in and out.
        g_signedIn[1] = 102;
        Push(2, 0x4000);
        std::this_thread::sleep_for(std::chrono::milliseconds(1050));
        assert(ps5::input::Poll(1, pad) && pad.buttons == 0x1000);
        g_signedIn[1] = -1;
        std::this_thread::sleep_for(std::chrono::milliseconds(1050));
        assert(!ps5::input::Poll(1, pad) && g_closes == 1 && g_opens == 2);
    }

    void Sound()
    {
        std::vector<float> in(256 * 6);
        const auto fill = [&](float l, float r, float c, float lfe, float ls, float rs) {
            for (size_t i = 0; i < 256; i++)
            {
                const float frame[6] = { l, r, c, lfe, ls, rs };
                std::copy(frame, frame + 6, &in[i * 6]);
            }
        };
        ps5::audio::Write(in.data(), 256);              // before it is open: dropped
        assert(!ps5::audio::QueuedFrames());
        g_hold = true;
        assert(ps5::audio::Open() && ps5::audio::Open());
        // The output is stuck: writes never wait, and stop at the ring's end.
        for (int i = 0; i < 100; i++) { fill(0.001f * float(i + 1), 0, 0, 0, 0, 0); ps5::audio::Write(in.data(), 256); }
        assert(ps5::audio::QueuedFrames() >= 63 && ps5::audio::QueuedFrames() <= 64);
        g_hold = false;
        while (ps5::audio::QueuedFrames()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        fill(0.1f, 0.2f, 0.1f, 0.2f, 0.3f, 1.0f);
        ps5::audio::Write(in.data(), 256);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        ps5::audio::Close();
        assert(ps5::audio::Underruns() > 0);

        // Every block once, in order; then the fold, clipped on the right.
        int next = 1;
        bool folded = false;
        for (const auto& block : g_blocks)
        {
            if (block[0] == 0) continue;
            if (next <= 64)
            {
                assert(std::fabs(block[0] - 0.001f * float(next)) < 1e-6f && block[1] == 0);
                next++;
                continue;
            }
            if (block[1] == 0) { assert(next == 65); next++; continue; }   // one more, taken as the ring was filled
            assert(std::fabs(block[510] - (0.1f + 0.07071f + 0.1f + 0.21213f)) < 1e-5f && block[511] == 1.0f);
            folded = true;
        }
        assert(next >= 65 && folded);
    }

    void Display()
    {
        const auto mode = [](uint32_t w, uint32_t h, uint32_t mhz) {
            VkDisplayModePropertiesKHR m{};
            m.displayMode = (VkDisplayModeKHR)uintptr_t(g_modes.size() + 1);
            m.parameters = { { w, h }, mhz };
            g_modes.push_back(m);
        };
        const char* error = nullptr;
        const auto instance = reinterpret_cast<VkInstance>(uintptr_t(1));
        assert(!ps5::display::CreateSurface(instance, 60.0, error) && error);
        // As the driver lists them.
        mode(3840, 2160, 119880); mode(3840, 2160, 59940); mode(2560, 1440, 59940); mode(1920, 1080, 60000);
        assert(ps5::display::CreateSurface(instance, 60.0, error) && !error);
        assert(g_made.displayMode == g_modes[1].displayMode && g_made.imageExtent.width == 3840 && g_made.imageExtent.height == 2160);
        assert(std::fabs(ps5::display::RefreshHz() - 59.94) < 1e-9);
        // Nobody asked for 120 Hz: the driver is not to see that the title may
        // have it, the pictures keep their rate and there is nothing to put back.
        assert(__wrap_sceVideoOutOpen(255, 0, 0, nullptr) == 5);
        assert(!std::strcmp(std::getenv("PS5_VIDEOOUT_PARAM_JSON"), "/app0/none.json"));
        ps5::display::Restore();
        assert(g_flipRate == 0 && g_outputs.empty());
    }

    // The same with frame generation, in a process of its own (main).
    void FastDisplay()
    {
        const char* error = nullptr;
        const auto instance = reinterpret_cast<VkInstance>(uintptr_t(1));
        const auto mode = [](uint64_t handle, uint32_t mhz) {
            VkDisplayModePropertiesKHR m{};
            m.displayMode = (VkDisplayModeKHR)uintptr_t(handle);
            m.parameters = { { 3840, 2160 }, mhz };
            return m;
        };
        assert(__wrap_sceVideoOutOpen(255, 0, 0, nullptr) == 5);
        // Refused: the console's own rate, as without it.
        g_modes = { mode(2, 59940) };
        assert(ps5::display::CreateSurface(instance, 60.0, error) && g_made.displayMode == g_modes[0].displayMode);
        assert(std::fabs(ps5::display::RefreshHz() - 59.94) < 1e-9 && g_flipRate == 0);
        ps5::display::Restore();
        assert(g_outputs.empty() && !std::getenv("PS5_VIDEOOUT_PARAM_JSON"));
        assert(!ps5::display::Doubles());
        // Taken: a picture for each refresh, 59.94 a second to the title.
        g_modes = { mode(1, 119880), mode(2, 59940) };
        assert(ps5::display::CreateSurface(instance, 60.0, error) && g_made.displayMode == g_modes[0].displayMode);
        assert(std::fabs(ps5::display::RefreshHz() - 59.94) < 1e-9 && g_flipRate == 0 && ps5::display::Doubles());
        // Put back once.
        ps5::display::Restore();
        ps5::display::Restore();
        assert(g_outputs == std::vector<unsigned>{ 1 });
    }
}

// Names through the console, addresses as they are written.
static void Lookups()
{
    uint32_t address = 0;
    assert(ps5::Lookup("relay.test", address) && address == htonl(0x7F000002));
    assert(!ps5::Lookup("nowhere.test", address) && !ps5::Lookup("1.2.3.400", address));
    assert(ps5::Lookup("192.168.1.20", address) && address == htonl(0xC0A80114));
    assert(g_pools == 1 && g_resolvers == 0);
}

void online::Stop() {}

// The debug menu's ways to play with friends, as the run is given them.
static void Friends()
{
    assert(!ps5::process::HostPassword("sesame"));   // no relay is running
    // Where the settings can be kept, an earlier run of this test kept some.
    ps5::process::KeepSettings({ { "MW2_NETWORK", "" }, { "MW2_HOST_PASSWORD", "" } });
    const auto is = [](const char* name, const char* value) {
        const char* has = std::getenv(name);
        return value ? has && !std::strcmp(has, value) : !has;
    };
#ifdef WAW_TITLE_MP
    constexpr const char* kNobody = "lan";
#else
    constexpr const char* kNobody = "none";
#endif
    setenv("MW2_HOST_PASSWORD", "sesame", 1);
    setenv("MW2_FRIEND_PASSWORD", "barley", 1);
    setenv("MW2_NETWORK", "join", 1);
    ps5::process::Begin();                     // no address: nobody to join
    assert(is("MW2_NETWORK", kNobody) && is("MW2_ONLINE_PLAY", "join") && is("MW2_HOST", nullptr) && is("MW2_SERVER", nullptr));
    setenv("MW2_NETWORK", "join", 1);
    setenv("MW2_FRIEND", "192.168.1.20", 1);
    ps5::process::Begin();
    assert(is("MW2_NETWORK", "server") && is("MW2_SERVER", "192.168.1.20") && is("MW2_SERVER_PASSWORD", "barley") && is("MW2_HOST", nullptr));
    unsetenv("MW2_SERVER");
    setenv("MW2_NETWORK", "host", 1);
    ps5::process::Begin();
    assert(is("MW2_NETWORK", "server") && is("MW2_HOST", "1") && is("MW2_SERVER_PASSWORD", "sesame"));
    // The kind earlier builds made is made again where it can be kept, which
    // here takes a folder of the console's name.
    const bool keeps = access("/app0", W_OK) == 0;
    setenv("MW2_NETWORK", "host", 1);
    setenv("MW2_HOST_PASSWORD", "abc2def3", 1);
    ps5::process::Begin();
    const std::string made = std::getenv("MW2_HOST_PASSWORD");
    assert(made.size() == (keeps ? 10 : 8) && is("MW2_SERVER_PASSWORD", made.c_str()));
    ps5::process::Begin();                     // and then stays
    assert(is("MW2_HOST_PASSWORD", made.c_str()));
    unsetenv("MW2_HOST");
    unsetenv("MW2_SERVER_PASSWORD");
    // What older versions had besides is Off, and no server is one the player
    // did not type, whatever the settings file says.
    for (const char* old : { "server", "lan", "none", "" })
    {
        setenv("MW2_NETWORK", old, 1);
        setenv("MW2_SERVER", "relay.example", 1);
        ps5::process::Begin();
        assert(is("MW2_NETWORK", kNobody) && is("MW2_ONLINE_PLAY", "none") && is("MW2_SERVER", nullptr) && is("MW2_SERVER_PASSWORD", nullptr) && is("MW2_HOST", nullptr));
        assert(is("MW2_LAN_ALONE", std::strcmp(kNobody, "lan") ? nullptr : "1"));
    }
}

int main()
{
    if (const pid_t child = fork(); child == 0)
    {
        setenv("MW2_FRAME_GEN", "amd", 1);
        FastDisplay();
        _Exit(0);
    }
    else
    {
        int status = -1;
        assert(child > 0 && waitpid(child, &status, 0) == child && status == 0);
    }
    setenv("MW2_NAME", "Somebody", 1);         // a name typed in an earlier build
    ps5::process::Begin();
    assert(g_ieee == 1);
    // The console's name for the player, no longer than the title's names.
    assert(!std::strcmp(std::getenv("MW2_NAME"), "sixteen_letters"));
    assert(!std::strcmp(std::getenv("MW2_UNLOCK_ALL"), "0"));   // unless the settings say otherwise
    if (access("/app0", W_OK) == 0)
    {
        assert(ps5::process::TakeInvite().empty() && ps5::process::LeaveInvite("one") && ps5::process::TakeInvite() == "one" && ps5::process::TakeInvite().empty());
    }
    Friends();
    Controllers();
    Sound();
    Lookups();
    Display();
    // Starting again asks the shell for nothing yet, and keeps what the title was started with.
    ps5::process::Restart();
    assert(g_exits == 1 && g_nextTitle == "default.xex" && install::LaunchData().size() == 2);
    ps5::process::ChangeTo("default_mp.xex", false);
    assert(g_exits == 2 && g_nextTitle == "default_mp.xex" && install::LaunchData().empty());
    if (!setjmp(g_ended)) { __wrap_exit(3); std::abort(); }
    std::puts("ps5 input, sound, display and exit: ok");
}
