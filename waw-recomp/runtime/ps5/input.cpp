// The console's controllers as the title's (ps5.h). No SDK header declares the
// pad service; the calls and the sample's layout are those PS5_VulkanTemplate's
// ps5/src/platform.c (MIT) runs with.
#ifdef MW2_PS5
#include "ps5.h"
#include "../log.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>

extern "C"
{
    struct ps5_user_list { int32_t user[4]; };
    int sceUserServiceInitialize(const void* params);
    int sceUserServiceGetInitialUser(int32_t* user);
    int sceUserServiceGetLoginUserIdList(ps5_user_list* list);
    int scePadInit(void);
    int scePadOpen(int32_t user, int32_t type, int32_t index, const void* params);
    int scePadGetHandle(int32_t user, int32_t type, int32_t index);
    int scePadRead(int32_t handle, void* samples, int32_t capacity);
    int scePadClose(int32_t handle);
    int scePadSetVibrationMode(int32_t handle, int32_t mode);
    int scePadSetVibration(int32_t handle, const void* motors);
}

namespace
{
    using Clock = std::chrono::steady_clock;

    struct Sample
    {
        uint32_t buttons;
        uint8_t leftX, leftY, rightX, rightY, l2, r2;
        uint8_t reserved[66];
        int32_t connected;
        uint64_t timestamp;
        uint8_t rest[32];
    };
    static_assert(sizeof(Sample) == 120 && offsetof(Sample, connected) == 0x4C &&
                  offsetof(Sample, timestamp) == 0x50, "the pad service's sample");

    // The system has the controller (the PS button's menus): not the title's.
    constexpr uint32_t kIntercepted = 0x80000000u;
    constexpr int kTwoMotors = 2;   // the other mode is the DualSense's haptics
    constexpr int kSamples = 64;    // the most the service keeps

    // The console's bit, and XINPUT_GAMEPAD's. The touch pad pressed is Back,
    // which is the scoreboard and the objectives; Options is Start.
    constexpr struct { uint32_t pad; uint16_t title; } kButtons[] = {
        { 0x00000010, 0x0001 }, { 0x00000040, 0x0002 }, { 0x00000080, 0x0004 }, { 0x00000020, 0x0008 },
        { 0x00000008, 0x0010 }, { 0x00100000, 0x0020 }, { 0x00000002, 0x0040 }, { 0x00000004, 0x0080 },
        { 0x00000400, 0x0100 }, { 0x00000800, 0x0200 }, { 0x00004000, 0x1000 }, { 0x00002000, 0x2000 },
        { 0x00008000, 0x4000 }, { 0x00001000, 0x8000 },
    };

    struct Player
    {
        int32_t user = -1, handle = -1;
        bool connected = false;
        ps5::input::Pad pad;
        uint8_t motors[2] = { 0, 0 };
    };

    std::mutex g_lock;
    Player g_players[4];
    bool g_started = false, g_service = false;
    int32_t g_first = -1;               // who started the title
    int32_t g_refused = -1;             // said once, not once a second
    Clock::time_point g_nextScan{};

    // 0..255 with 128 at rest, to the full range either way. The title has a
    // dead zone of its own.
    int16_t Axis(uint8_t value)
    {
        const int from = int(value) - 128;
        return int16_t(from < 0 ? from * 256 : from * 32767 / 127);
    }
    // The title's Y points up and the pad's down.
    int16_t Upward(uint8_t value) { return int16_t(std::clamp(-int(Axis(value)), -32768, 32767)); }

    bool Give(Player& player, int32_t user)
    {
        int32_t handle = scePadOpen(user, 0, 0, nullptr);
        if (handle < 0) handle = scePadGetHandle(user, 0, 0);   // open in this process already
        if (handle < 0)
        {
            if (g_refused != user) LOGW("ps5: user %d's controller would not open (%08X)", int(user), unsigned(handle));
            g_refused = user;
            return false;
        }
        if (g_refused == user) g_refused = -1;
        player = {};
        player.user = user;
        player.handle = handle;
        scePadSetVibrationMode(handle, kTwoMotors);
        LOGI("ps5: controller %d is user %d's", int(&player - g_players), int(user));
        return true;
    }

    // Who is signed in, about once a second. The first controller stays with
    // whoever started the title; the others go with their users.
    void Scan()
    {
        const auto now = Clock::now();
        if (g_started && now < g_nextScan) return;
        g_nextScan = now + std::chrono::seconds(1);
        if (!g_started)
        {
            g_started = true;
            sceUserServiceInitialize(nullptr);   // refused when it already is, which is as good
            const int user = sceUserServiceGetInitialUser(&g_first), pads = scePadInit();
            g_service = user >= 0 && pads >= 0;
            if (!g_service) LOGE("ps5: no controllers: user service %08X, pad service %08X", unsigned(user), unsigned(pads));
        }
        if (!g_service) return;
        // The device may not be published yet when a title starts.
        if (g_players[0].handle < 0) Give(g_players[0], g_first);

        ps5_user_list list = { { -1, -1, -1, -1 } };
        if (sceUserServiceGetLoginUserIdList(&list) < 0) return;
        for (int i = 1; i < 4; i++)
        {
            Player& player = g_players[i];
            if (player.handle < 0 || std::find(std::begin(list.user), std::end(list.user), player.user) != std::end(list.user))
                continue;
            LOGI("ps5: controller %d: its user signed out", i);
            scePadClose(player.handle);
            player = {};
        }
        for (const int32_t user : list.user)
        {
            if (user < 0 || user == g_first) continue;
            Player* free = nullptr;
            bool known = false;
            for (int i = 1; i < 4; i++)
            {
                known |= g_players[i].handle >= 0 && g_players[i].user == user;
                if (!free && g_players[i].handle < 0) free = &g_players[i];
            }
            if (!known && free) Give(*free, user);
        }
    }

    void Read(Player& player)
    {
        Sample samples[kSamples];
        const int count = scePadRead(player.handle, samples, kSamples);
        if (count < 0) { player.connected = false; player.pad = {}; return; }
        // Oldest first, and none when nothing is new: the last state stands.
        if (!count) return;
        const Sample& last = samples[std::min(count, kSamples) - 1];
        player.connected = last.connected != 0;
        player.pad = {};
        if (!player.connected || (last.buttons & kIntercepted)) return;
        for (const auto& button : kButtons)
            if (last.buttons & button.pad) player.pad.buttons |= button.title;
        player.pad.leftTrigger = last.l2;
        player.pad.rightTrigger = last.r2;
        player.pad.leftX = Axis(last.leftX);
        player.pad.leftY = Upward(last.leftY);
        player.pad.rightX = Axis(last.rightX);
        player.pad.rightY = Upward(last.rightY);
    }
}

bool ps5::input::Poll(uint32_t user, Pad& out)
{
    out = {};
    if (user >= 4) return false;
    std::lock_guard lock(g_lock);
    Scan();
    Player& player = g_players[user];
    if (player.handle < 0) return false;
    Read(player);
    out = player.pad;
    return player.connected;
}

bool ps5::input::Connected(uint32_t user)
{
    Pad ignored;
    return Poll(user, ignored);
}

void ps5::input::Rumble(uint32_t user, uint16_t low, uint16_t high)
{
    if (user >= 4) return;
    std::lock_guard lock(g_lock);
    Player& player = g_players[user];
    if (player.handle < 0) return;
    const uint8_t motors[2] = { uint8_t(low >> 8), uint8_t(high >> 8) };
    // The title says so every frame, changed or not.
    if (!std::memcmp(motors, player.motors, sizeof motors)) return;
    if (scePadSetVibration(player.handle, motors) >= 0) std::memcpy(player.motors, motors, sizeof motors);
}
#endif  // MW2_PS5
