// XamInput* -- gamepad state. Backed by SDL3 when available; otherwise reports
// "no controller connected" unless an explicit diagnostic input script is set.
// On Android the touch controls and any physical pad (android/) answer first.
#if __has_include(<ppc_recomp_shared.h>)
#include <ppc_recomp_shared.h>
#else
#include "../../ppc/ppc_recomp_shared.h"
#endif
#include "kernel.h"
#include "../guest.h"
#include "../log.h"
#include "../diagnostics.h"
#include "../console.h"
#include "../online/service.h"
#include "../player.h"
#include "../friends.h"
#include "../guide.h"
#include "../signin.h"
#include "../stutters.h"
#include "../gpu/vulkan/renderer.h"
#include "../gpu/vulkan/presenter.h"
#include "../menu_pointer.h"
#include "../mouse_look.h"
#include "../title.h"
#include "../title_pulse.h"
#include "../env.h"

#ifdef MW2_PS5
#include "../ps5/debug_menu.h"
#include "../ps5/invite.h"
#include "../ps5/keyboard.h"
#include "../ps5/ps5.h"
#endif

#include <atomic>
#include <chrono>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace
{
    // XINPUT_GAMEPAD, big-endian in guest memory.
    struct XInputGamepad
    {
        be16 buttons;
        uint8_t leftTrigger;
        uint8_t rightTrigger;
        be16 thumbLX, thumbLY, thumbRX, thumbRY;
    };
    struct XInputState
    {
        be32 packet;
        XInputGamepad gamepad;
    };
    struct XInputVibration { be16 left, right; };
    struct XInputCapabilities
    {
        uint8_t type, subType;
        be16 flags;
        XInputGamepad gamepad;
        XInputVibration vibration;
    };

    constexpr uint16_t BTN_DPAD_UP=0x0001, BTN_DPAD_DOWN=0x0002, BTN_DPAD_LEFT=0x0004,
        BTN_DPAD_RIGHT=0x0008, BTN_START=0x0010, BTN_BACK=0x0020, BTN_LTHUMB=0x0040,
        BTN_RTHUMB=0x0080, BTN_LB=0x0100, BTN_RB=0x0200, BTN_A=0x1000, BTN_B=0x2000,
        BTN_X=0x4000, BTN_Y=0x8000;

    struct Named { const char* name; uint16_t bit; };
    constexpr Named kButtons[] = {
        { "up", BTN_DPAD_UP }, { "down", BTN_DPAD_DOWN }, { "left", BTN_DPAD_LEFT },
        { "right", BTN_DPAD_RIGHT }, { "start", BTN_START }, { "back", BTN_BACK },
        { "lthumb", BTN_LTHUMB }, { "rthumb", BTN_RTHUMB }, { "lb", BTN_LB },
        { "rb", BTN_RB }, { "a", BTN_A }, { "b", BTN_B }, { "x", BTN_X }, { "y", BTN_Y },
        { "guide", signin::kGuide },
    };

    // What MW2_INPUT_SCRIPT does with the mouse this poll (ScriptedButtons):
    // `at<x>/<y>` puts a menu's pointer at that part of the frame, `click`
    // holds the left button and `turn<dx>/<dy>` moves the mouse that many
    // counts, with no window and no hand.
    struct ScriptedMouse
    {
        bool pointing = false;
        float x = 0, y = 0;
        bool click = false;
        bool turning = false;   // a `turn` is under way, or only just over
        float dx = 0, dy = 0;   // its counts that MouseInputs has not taken yet
    } g_scriptMouse;

    // The keyboard, for when there is no controller. Only useful with the window
    // open, since that is what gives SDL a focused surface to read keys from.

    // MW2_INPUT_SCRIPT="2.5:start,6:a" presses buttons at fixed times, so a title
    // can be driven to a screen without a hand on the controller, and a bring-up
    // run reproduces the same path twice.
    //
    // An entry may name `lt` or `rt` for a trigger rather than a button, or a
    // stick direction -- `lx+ lx- ly+ ly- rx+ rx- ry+ ry-` -- and may carry a
    // third field giving how long to hold it: "40:lt:25" aims down the sights for
    // twenty-five seconds. Some of what the renderer does only happens while a
    // trigger is held -- MW2 turns its depth of field on when the player aims --
    // and some screens only respond to a stick: the first-boot brightness screen
    // will not accept anything until the slider has been moved, so a run that
    // only presses buttons sits on it forever. A name ending in `@2`, `@3` or
    // `@4` is that player's controller, which the script then stands in for:
    // "5:a@2" is the second player's A. The first player's mouse can be
    // scripted too (Windows): `at<x>/<y>` rests the pointer at that part of
    // the frame while a menu is up, "30:at0.2/0.45:1" a fifth of the way
    // across and 0.45 of the way down for a second; `click` holds the left
    // button; and `turn<dx>/<dy>` moves the mouse that many counts, evenly
    // over the hold time, "80:turn1000/0:1" a thousand to the right in a second.
    // `bit` names a button; the trigger and stick pseudo-names set `trigger` or
    // `axis` instead, and `held` is how long the press lasts.
    struct Press
    {
        double at; uint16_t bit; int trigger = -1; double held = 0.2;
        int axis = -1; int16_t value = 0; uint32_t user = 0;
        enum class Mouse { None, Pointer, Click, Turn } mouse = Mouse::None;
        float x = 0, y = 0;     // the pointer's place, or a turn's counts
        float sent = 0;         // how much of a turn has been handed over, of 1
    };
    std::vector<Press> g_script;
    uint8_t g_scriptTriggers[4][2]{};
    int16_t g_scriptAxes[4][4]{};
    bool g_scriptAxisHeld[4][4]{};
    bool g_scripted[4]{};   // the script presses something on this controller

    // "lx+" is the left stick's X pushed fully one way, "ly-" the other.
    bool NamedAxis(const std::string& name, int& axis, int16_t& value)
    {
        if (name.size() != 3 || (name[2] != '+' && name[2] != '-')) return false;
        const int stick = name[0] == 'l' ? 0 : name[0] == 'r' ? 2 : -1;
        const int which = name[1] == 'x' ? 0 : name[1] == 'y' ? 1 : -1;
        if (stick < 0 || which < 0) return false;
        axis = stick + which;
        value = name[2] == '+' ? int16_t(32767) : int16_t(-32768);
        return true;
    }
    std::once_flag g_scriptOnce;
    std::chrono::steady_clock::time_point g_scriptStart;

    // One entry, "<seconds>:<name>[:<held>]", its time counted from `from`.
    void AddScriptEntry(const std::string& entry, double from)
    {
        const size_t colon = entry.find(':');
        if (colon == std::string::npos) return;
        const double when = from + std::atof(entry.substr(0, colon).c_str());
        std::string name = entry.substr(colon + 1);
        double held = 0.2;
        const size_t second = name.find(':');
        if (second != std::string::npos)
        {
            held = std::atof(name.substr(second + 1).c_str());
            if (held <= 0.0) held = 0.2;
            name = name.substr(0, second);
        }
        uint32_t user = 0;
        if (name.size() > 2 && name[name.size() - 2] == '@')
        {
            user = uint32_t(name.back() - '1') & 3;
            name.resize(name.size() - 2);
        }
        const size_t before = g_script.size();
        int axis = -1; int16_t value = 0;
        float x = 0, y = 0;
        if (name == "lt" || name == "rt")
            g_script.push_back({ when, 0, name == "lt" ? 0 : 1, held });
        else if (NamedAxis(name, axis, value))
            g_script.push_back({ when, 0, -1, held, axis, value });
        else if (name == "click")
            g_script.push_back({ when, 0, -1, held, -1, 0, 0, Press::Mouse::Click });
        else if (std::sscanf(name.c_str(), "at%f/%f", &x, &y) == 2)
            g_script.push_back({ when, 0, -1, held, -1, 0, 0, Press::Mouse::Pointer, x, y });
        else if (std::sscanf(name.c_str(), "turn%f/%f", &x, &y) == 2)
            g_script.push_back({ when, 0, -1, held, -1, 0, 0, Press::Mouse::Turn, x, y });
        else
            for (const Named& button : kButtons)
                if (name == button.name)
                    g_script.push_back({ when, button.bit, -1, held });
        for (size_t i = before; i < g_script.size(); i++) g_script[i].user = user;
        if (g_script.size() > before) g_scripted[user] = true;
    }

    void AddScriptEntries(const std::string& line, double from)
    {
        for (size_t at = 0; at <= line.size(); )
        {
            size_t comma = line.find(',', at);
            if (comma == std::string::npos) comma = line.size();
            AddScriptEntry(line.substr(at, comma - at), from);
            at = comma + 1;
        }
    }

    // MW2_INPUT_LIVE=<file>: a script written while the game runs. Timed
    // input cannot play a level: the prompt comes when it comes, and where
    // the player ends up after ten seconds of walking is not where the
    // script's author thought. So each line added to the file is a script
    // whose times count from the moment the line is read, "0:ly+:3,1:a", and
    // whoever writes it looks at the dumped frames in between. A line
    // starting with `!` is a console command instead: "!viewpos". The file
    // is read from where the last read ended, a line once its newline is
    // there, ten times a second.
    void ReadLiveScript(double now)
    {
        static const char* path = diag::Text("MW2_INPUT_LIVE");
        static double next = 0.0;
        static long offset = 0;
        static std::string partial;
        if (!path || now < next) return;
        next = now + 0.1;
        std::FILE* file = std::fopen(path, "rb");
        if (!file) return;
        char buffer[1024];
        size_t got = 0;
        if (std::fseek(file, offset, SEEK_SET) == 0)
            while ((got = std::fread(buffer, 1, sizeof buffer, file)) > 0)
            {
                partial.append(buffer, got);
                offset += long(got);
            }
        std::fclose(file);
        for (size_t end; (end = partial.find('\n')) != std::string::npos; partial.erase(0, end + 1))
        {
            std::string line = partial.substr(0, end);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            LOGI("input: live at %.2f s: %s", now, line.c_str());
            if (line[0] == '!') console::RunNow(line.c_str() + 1);
            else AddScriptEntries(line, now);
        }
    }

    uint16_t ScriptedButtons(uint32_t user)
    {
        if constexpr (!diag::kOn) return 0;
        std::call_once(g_scriptOnce, [] {
            g_scriptStart = std::chrono::steady_clock::now();
            const char* text = diag::Text("MW2_INPUT_SCRIPT");
            if (!text) return;
            AddScriptEntries(text, 0.0);
            static const char* kAxisNames[4] = { "left stick X", "left stick Y",
                                                 "right stick X", "right stick Y" };
            for (const Press& press : g_script)
                LOGI("input: controller %u, scripted %s at %.2f s for %.2f s (%04X)", press.user,
                     press.axis >= 0 ? kAxisNames[press.axis]
                                     : press.trigger < 0 ? "press"
                                     : press.trigger ? "right trigger" : "left trigger",
                     press.at, press.held, press.bit);
        });
        if (user == 0)
            ReadLiveScript(std::chrono::duration<double>(
                std::chrono::steady_clock::now() - g_scriptStart).count());
        g_scriptTriggers[user][0] = g_scriptTriggers[user][1] = 0;
        for (int i = 0; i < 4; i++) { g_scriptAxes[user][i] = 0; g_scriptAxisHeld[user][i] = false; }
        if (user == 0) g_scriptMouse.pointing = g_scriptMouse.click = g_scriptMouse.turning = false;
        if (!g_scripted[user]) return 0;

        // A press lasts long enough for a title polling at 60 Hz to see it and
        // short enough not to repeat, unless the entry asked to hold it.
        const double now = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - g_scriptStart).count();
        uint16_t buttons = 0;
        for (Press& press : g_script)
        {
            if (press.mouse == Press::Mouse::Turn)
            {
                // The counts due by now, whichever poll comes for them: the
                // last of them may fall due after the hold time is over, and
                // the view goes on turning for a moment after that.
                if (press.user != user || now < press.at || now >= press.at + press.held + 0.5) continue;
                const float done = float(std::min((now - press.at) / press.held, 1.0));
                g_scriptMouse.dx += press.x * (done - press.sent);
                g_scriptMouse.dy += press.y * (done - press.sent);
                press.sent = done;
                g_scriptMouse.turning = true;
                continue;
            }
            if (press.user != user || now < press.at || now >= press.at + press.held) continue;
            if (press.mouse == Press::Mouse::Pointer)
            {
                g_scriptMouse.pointing = true;
                g_scriptMouse.x = press.x;
                g_scriptMouse.y = press.y;
            }
            else if (press.mouse == Press::Mouse::Click) g_scriptMouse.click = true;
            else if (press.axis >= 0)
            {
                g_scriptAxes[user][press.axis] = press.value;
                g_scriptAxisHeld[user][press.axis] = true;
            }
            else if (press.trigger < 0) buttons |= press.bit;
            else                        g_scriptTriggers[user][press.trigger] = 255;
        }
        return buttons;
    }

    // A scripted stick entry moves nothing on its own, so a run with no pad
    // attached still has to take the path that applies it.
    bool ScriptedAxesHeld(uint32_t user)
    {
        for (bool held : g_scriptAxisHeld[user]) if (held) return true;
        return false;
    }

    // The packet number tells the title whether anything has changed since it
    // last looked. Incrementing it every poll says "changed" sixty times a second.
    struct Latch { uint32_t packet = 0; uint16_t buttons = 0; uint8_t triggers[2]{}; int16_t axes[4]{}; };
    Latch g_latch[4];
}

PPC_FUNC(__imp__XamInputGetState)
{
    // The title polls input once a frame from its main thread, which makes this
    // the cheapest place to hand the engine a scripted console command, and
    // what says its main thread still comes round (title_pulse.h).
    if (const title_pulse::Round round = title_pulse::Beat(); round.seconds >= title_pulse::kWorthSaying)
        LOGI("title: its main thread came round after %d s; within that, %d s at the most without a fastfile read or a new pipeline",
             round.seconds, round.still);
    online::Frame();
    console::Pump(ctx, base);

    uint32_t user  = ctx.r3.u32;
    uint32_t sAddr = ctx.r5.u32;
    auto* out = GuestPtr<XInputState>(sAddr);
    if (!out) { ctx.r3.u64 = X_ERROR_DEVICE_NOT_CONNECTED; return; }

#ifdef MW2_PS5
    // The touch controls and any physical pad, merged by the Android layer.
    // User 0 always answers: the on-screen pad stands in for a controller,
    // and a title told there is none on user 0 stops on its "please
    // reconnect the controller" screen and waits there.
    {
        // A controller the Android layer does not have falls through to the
        // diagnostic input script below, as on a desktop build without SDL.
#ifdef MW2_PS5
        namespace pads = ps5::input;
#else
        namespace pads = android::input;
#endif
        pads::Pad pad;
        if (pads::Poll(user, pad))
        {
            // The diagnostic input script presses on top of the pad, as on the
            // desktop: a measurement run is the same path twice with no hand
            // on the screen.
            pad.buttons |= ScriptedButtons(user & 3);
            // The sign-in screen's bookkeeping: which controller pressed last
            // is the one the title's "Do you wish to sign in?" is answered
            // for (signin::Ask), and a press that answered it is not the
            // title's too.
#ifdef MW2_PS5
            // The touch pad and Options together open the debug menu
            // (ps5/debug_menu.h), where a desktop build has the guide; the
            // left stick moves through a screen as the d-pad does.
            const uint16_t stick = pad.leftY > 16000 ? 0x0001 : pad.leftY < -16000 ? 0x0002 : 0;
            const bool guide = (pad.buttons & 0x0030) == 0x0030;
            const uint16_t held = uint16_t(pad.buttons | stick | (guide ? signin::kGuide : 0));
            const bool typing = ps5::keyboard::Input(user & 3, held);
            const bool picking = friends::Input(user & 3, typing ? uint16_t(0) : held) || typing;
            const bool asking = ps5::invite::Input(user & 3, picking ? uint16_t(0) : held) || picking;
            const bool guided = ps5::menu::Input(user & 3, asking ? uint16_t(0) : held) || asking;
            if (signin::Input(user & 3, guided ? uint16_t(0) : held) || guided) pad = {};
#else
            if (signin::Input(user & 3, pad.buttons)) pad.buttons = 0;
#endif
            int16_t axes[4] = { pad.leftX, pad.leftY, pad.rightX, pad.rightY };
            uint8_t triggers[2] = { std::max(pad.leftTrigger, g_scriptTriggers[user & 3][0]),
                                    std::max(pad.rightTrigger, g_scriptTriggers[user & 3][1]) };
            if (user == 0)
            {
                // The same hand-off the desktop build makes: what the player did
                // is seen first, then the autopilot may add to it.
                player::SawPad(pad.buttons, triggers[1]);
                player::Press press = player::Press::None;
                if (player::Steer(axes, press))
                    switch (press)
                    {
                    case player::Press::A:    pad.buttons |= 0x1000; break;
                    case player::Press::Up:   pad.buttons |= 0x0001; break;
                    case player::Press::Left: pad.buttons |= 0x0004; break;
                    case player::Press::Fire: triggers[1] = 255; break;
                    case player::Press::None: break;
                    }
            }
            for (int i = 0; i < 4; i++)
                if (g_scriptAxisHeld[user & 3][i]) axes[i] = g_scriptAxes[user & 3][i];

            Latch& latch = g_latch[user & 3];
            const bool changed = latch.buttons != pad.buttons ||
                                 std::memcmp(latch.triggers, triggers, sizeof triggers) != 0 ||
                                 std::memcmp(latch.axes, axes, sizeof axes) != 0;
            if (changed)
            {
                latch.packet++;
                latch.buttons = pad.buttons;
                std::memcpy(latch.triggers, triggers, sizeof triggers);
                std::memcpy(latch.axes, axes, sizeof axes);
            }

            out->packet               = latch.packet;
            out->gamepad.buttons      = pad.buttons;
            out->gamepad.leftTrigger  = triggers[0];
            out->gamepad.rightTrigger = triggers[1];
            out->gamepad.thumbLX      = uint16_t(axes[0]);
            out->gamepad.thumbLY      = uint16_t(axes[1]);
            out->gamepad.thumbRX      = uint16_t(axes[2]);
            out->gamepad.thumbRY      = uint16_t(axes[3]);
            ctx.r3.u64 = X_ERROR_SUCCESS;
            return;
        }
    }
#endif

    if (user < 4)
    {
        uint16_t buttons = ScriptedButtons(user);
        // As above: a scripted controller answers the sign-in question too.
        if (signin::Input(user, buttons)) buttons = 0;
        if (g_scripted[user])
        {
            Latch& latch = g_latch[user];
            const bool changed = latch.buttons != buttons ||
                std::memcmp(latch.triggers, g_scriptTriggers[user], sizeof latch.triggers) != 0 ||
                std::memcmp(latch.axes, g_scriptAxes[user], sizeof latch.axes) != 0;
            if (changed)
            {
                ++latch.packet;
                if (diag::Flag("MW2_INPUT_TRACE"))
                {
                    const double elapsed = std::chrono::duration<double>(
                        std::chrono::steady_clock::now() - g_scriptStart).count();
                    LOGI("input: delivered controller %u at %.3f s packet %u buttons %04X triggers %u/%u axes %d/%d/%d/%d",
                         user, elapsed, latch.packet, unsigned(buttons),
                         unsigned(g_scriptTriggers[user][0]), unsigned(g_scriptTriggers[user][1]),
                         int(g_scriptAxes[user][0]), int(g_scriptAxes[user][1]),
                         int(g_scriptAxes[user][2]), int(g_scriptAxes[user][3]));
                }
            }
            latch.buttons = buttons;
            std::memcpy(latch.triggers, g_scriptTriggers[user], sizeof latch.triggers);
            std::memcpy(latch.axes, g_scriptAxes[user], sizeof latch.axes);
            *out = XInputState{};
            out->packet = latch.packet;
            out->gamepad.buttons = buttons;
            out->gamepad.leftTrigger = latch.triggers[0];
            out->gamepad.rightTrigger = latch.triggers[1];
            out->gamepad.thumbLX = uint16_t(latch.axes[0]);
            out->gamepad.thumbLY = uint16_t(latch.axes[1]);
            out->gamepad.thumbRX = uint16_t(latch.axes[2]);
            out->gamepad.thumbRY = uint16_t(latch.axes[3]);
            ctx.r3.u64 = X_ERROR_SUCCESS;
            return;
        }
    }
    *out = XInputState{};
    ctx.r3.u64 = X_ERROR_DEVICE_NOT_CONNECTED;
}

PPC_FUNC(__imp__XamInputGetCapabilities)
{
    uint32_t user = ctx.r3.u32;
    auto* caps = GuestPtr<XInputCapabilities>(ctx.r5.u32);
    if (!caps) { ctx.r3.u64 = X_ERROR_DEVICE_NOT_CONNECTED; return; }
    if (user < 4) ScriptedButtons(user); // Capabilities may be queried before state.
    bool connected = user < 4 && g_scripted[user];
#ifdef MW2_PS5
    connected = connected || ps5::input::Connected(user);
#endif
    if (connected)
    {
        // What a wired 360 pad reports: every control it has at full range,
        // and both motors.
        *caps = XInputCapabilities{};
        caps->type = 1;      // XINPUT_DEVTYPE_GAMEPAD
        caps->subType = 1;   // XINPUT_DEVSUBTYPE_GAMEPAD
        caps->gamepad.buttons = 0xF3FF;
        caps->gamepad.leftTrigger = caps->gamepad.rightTrigger = 0xFF;
        caps->gamepad.thumbLX = caps->gamepad.thumbLY = uint16_t(0xFFFF);
        caps->gamepad.thumbRX = caps->gamepad.thumbRY = uint16_t(0xFFFF);
        caps->vibration.left = caps->vibration.right = uint16_t(0xFFFF);
        ctx.r3.u64 = X_ERROR_SUCCESS;
        return;
    }
    *caps = XInputCapabilities{};
    ctx.r3.u64 = X_ERROR_DEVICE_NOT_CONNECTED;
}

// XamInputSetState(user, flags, vibration): the left motor is the heavy, low
// frequency one, as SDL's first argument is. A 360 motor keeps its speed until
// the next call, so the rumble is given SDL's longest duration rather than
// none: with none, SDL also stops resending it to pads that let a rumble lapse.
PPC_FUNC(__imp__XamInputSetState)
{
    const uint32_t user = ctx.r3.u32;
    if (user >= 4) { ctx.r3.u64 = X_ERROR_DEVICE_NOT_CONNECTED; return; }
    auto* v = GuestPtr<XInputVibration>(ctx.r5.u32);
    if (!v) { ctx.r3.u64 = X_ERROR_BAD_ARGUMENTS; return; }
    // MW2_RUMBLE_TRACE: every call, with the time since the input script's
    // start, so two builds' rumble can be laid side by side.
    if (diag::Flag("MW2_RUMBLE_TRACE"))
        LOGI("rumble: controller %u at %.3f s motors %04X/%04X", user,
             std::chrono::duration<double>(std::chrono::steady_clock::now() - g_scriptStart).count(),
             unsigned(v->left), unsigned(v->right));
#ifdef MW2_PS5
    if (ps5::input::Connected(user))
    {
        ps5::input::Rumble(user, v->left, v->right);
        ctx.r3.u64 = X_ERROR_SUCCESS;
        return;
    }
#endif
    ctx.r3.u64 = X_ERROR_DEVICE_NOT_CONNECTED;
}
