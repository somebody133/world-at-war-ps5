#pragma once
// What the runtime asks of a PlayStation 5, for a homebrew title that links
// Mesa's RADV and the PS5 fork of the payload SDK's platform layer.
//
// The console is x86-64 and FreeBSD underneath, so most of the POSIX paths
// stand as they are. These do not:
//   memory   the guest's 4 GiB comes out of direct memory. An anonymous mapping
//            is charged to a title's flexible memory, some 448 MB in all, which
//            the guest's RAM alone is more than.
//   display  there is no window system: one display, driven by VK_KHR_display.
//   input    the pad service, a controller for each signed-in user.
//   audio    AudioOut, which takes 256 frames at a time -- the title's own.
//
// Nothing here has a dependency on the rest of the runtime but the log, so it
// is tested on Linux against stand-ins for the console's calls (tests/ps5/).
#ifdef MW2_PS5

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>

namespace ps5::memory
{
    // The whole guest space as address space only, with nothing behind it.
    // Null when the console refuses.
    uint8_t* Reserve(uint64_t bytes);
    // Puts one piece of zeroed memory at every one of the given offsets of the
    // reservation: once for a plain region, twice for the physical bank and its
    // aperture. A region placed this way is never backed on touch.
    bool Place(uint64_t bytes, const uint64_t* offsets, size_t count);
    // Backs a range nothing was placed in, readable, writable and zeroed. What
    // is backed already keeps its contents.
    bool Commit(uint64_t offset, uint64_t bytes);
    // From the fault handler: a page of the reservation touched for the first
    // time is backed, as Linux does by itself. False for an address outside the
    // reservation or inside a placed region, whose faults are the GPU watch's
    // (gpu/memory_watch.h) or a crash.
    bool CommitOnTouch(const void* address);
    // Everything given back, for a test.
    void Release();
}

namespace ps5::input
{
    struct Pad
    {
        uint16_t buttons = 0;       // XINPUT_GAMEPAD's bits
        uint8_t leftTrigger = 0, rightTrigger = 0;
        int16_t leftX = 0, leftY = 0, rightX = 0, rightY = 0;
    };

    // `user` is 0..3 as the console the title was made for numbers them: 0 is
    // whoever started the title, the rest are the others signed in.
    // False when that user has no controller switched on.
    bool Poll(uint32_t user, Pad& out);
    bool Connected(uint32_t user);
    // The heavy motor and the light one. They keep their speed until the next.
    void Rumble(uint32_t user, uint16_t low, uint16_t high);
}

namespace ps5::audio
{
    bool Open();
    void Close();
    // Interleaved 5.1 floats at 48 kHz, folded to stereo here. Never waits:
    // what there is no room for is dropped.
    void Write(const float* samples, uint32_t frames);
    // Blocks of 256 frames (5.333 ms) not yet handed to the console.
    uint32_t QueuedFrames();
    // Blocks of silence played because the mixer had given nothing.
    uint64_t Underruns();
}

#ifdef VULKAN_CORE_H_
namespace ps5::display
{
    // A swapchain's surface on the console's one display, at its largest mode:
    // 3840x2160 on a base PS5. `asked` is the refresh to prefer, in hertz.
    // Null with `error` said when the driver has none.
    VkSurfaceKHR CreateSurface(VkInstance instance, double asked, const char*& error);
    // How many pictures a second it shows, 0 before CreateSurface: what the
    // mode runs at, or half of it on a 120 Hz output (frame generation, or
    // MW2_OUTPUT_HZ=120).
    double RefreshHz();
}
#endif

namespace ps5::display
{
    // Whether the console would give this screen 120 Hz: 1 or 0, and -1 before
    // the output is open.
    int Takes120();
    // The output runs at 120 Hz with a picture for every refresh: two for each
    // of the title's frames (frame_gen.h).
    bool Doubles();
    // Puts a 120 Hz output back to the console's default, before the title
    // ends or gives way to another program.
    void Restore();
}

namespace ps5
{
    // The IPv4 address, in network order, that a name or a written-out address
    // stands for. Waits for the network.
    bool Lookup(const std::string& host, uint32_t& address);
}

namespace ps5::process
{
    // The first call of main: the log to the console's kernel log, the system's
    // splash screen away, and denormals kept. A title starts with them flushed
    // to zero, which the PowerPC's scalar arithmetic does not do; a thread
    // starts with what its creator has.
    void Begin();
    // Writes these switches into the title's settings file, which the next
    // start reads; an empty value takes one out. The other lines are kept.
    bool KeepSettings(std::initializer_list<std::pair<const char*, const char*>> settings);
    // The time of day, for the log, whose lines have the run's own.
    std::string TimeNow();
    // Starts the title's other program in this one's place: the campaign and
    // the multiplayer are two executables on the disc, and two files here,
    // eboot.bin and multiplayer.bin. `xex` is the disc's name of the one
    // wanted, `launchData` what the title leaves it, in hexadecimal. Comes
    // back only when it could not be started.
    void StartOther(const char* xex, const std::string& launchData);
    // The same from a run that is going on: it returns, the run shuts down
    // beside the caller, and StartOther is the last of that.
    void ChangeTo(const char* xex, bool keepsLaunchData);
    // An accepted invitation, for the title's other program to take up
    // (invite.h): left in the title's folder, and read there once. Empty when
    // there is none.
    bool LeaveInvite(const std::string& text);
    std::string TakeInvite();
    // This program again from the start, as the player asks in the debug menu:
    // it goes on where the settings have it now. ChangeTo's way.
    void Restart();
    // Another password for the relay this run hosts, which it takes at once.
    // False when it hosts none.
    bool HostPassword(const std::string& password);
    // Whether anybody else's game has reached that relay.
    bool Reached();
    // The program that compiled this title on the console, which leaves itself
    // in the title's folder to do it again. Starting it is ChangeTo's way.
    bool HasBuilder();
    // The title's own folder as other programs on the console see it, such as
    // "/data/homebrew/PPSA99241": /app0 is a name only the title has for it.
    std::string Folder();
    void StartBuilder();
    // Ends the title. Returning from main or exit() is taken for a crash by
    // the console; the shell has to be asked, and closes the title in its time.
    // A line in the console's own notifications, for what the player has to
    // put right and the title cannot show.
    void Tell(const std::string& text);

    // The build sends exit, _exit and a return from main here (process.cpp).
    [[noreturn]] void End(int status);
}

#endif  // MW2_PS5
