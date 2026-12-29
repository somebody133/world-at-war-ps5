// The console's display through VK_KHR_display (ps5.h).
#if defined(MW2_PS5) && defined(MW2_HAVE_VULKAN)
#ifndef MW2_VULKAN_DYNAMIC
#include <vulkan/vulkan.h>
#endif
#include "ps5.h"
#include "frame_gen.h"
#include "../log.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <vector>

extern "C"
{
    // The driver opens VideoOut, once for the process, and keeps the handle to
    // itself: the link's --wrap=sceVideoOutOpen brings the call here, for the
    // refresh to be put back.
    int __real_sceVideoOutOpen(int user, int bus, int index, const void* parameters);
    int __wrap_sceVideoOutOpen(int user, int bus, int index, const void* parameters);
    int sceVideoOutIsOutputSupported(int handle, unsigned mode, const void*, const void*, const void*);
    int sceVideoOutConfigureOutput(int handle, unsigned mode, const void*, const void*, const void*);
}

namespace
{
    std::atomic<int> g_output{ -1 };
    std::atomic<bool> g_fast{ false };
    constexpr unsigned kDefaultOutput = 1, kFastOutput = 15;   // 59.94 and 119.88 Hz

    // The screen refreshes at 119.88 Hz for frame generation alone, which has a
    // picture for every refresh.
    bool FastAsked()
    {
        static const bool asked = ps5::frame_gen::WantsFastOutput();
        return asked;
    }

    std::atomic<double> g_hz{ 0 };
    std::atomic<bool> g_doubles{ false };

    // An entry point of an extension nothing else here uses, so it is asked
    // for by name rather than listed in vulkan_functions.inc.
    template <typename Function>
    Function Named(VkInstance instance, const char* name)
    {
        return reinterpret_cast<Function>(vkGetInstanceProcAddr(instance, name));
    }

    template <typename Record, typename Call>
    std::vector<Record> All(Call&& call)
    {
        uint32_t count = 0;
        if (call(&count, nullptr) != VK_SUCCESS || !count) return {};
        std::vector<Record> records(count);
        if (call(&count, records.data()) != VK_SUCCESS) return {};
        records.resize(count);
        return records;
    }

    // The largest picture, and of its modes the one nearest the rate asked
    // for: the driver lists 119.88 Hz before 59.94, and the title draws 60.
    const VkDisplayModePropertiesKHR* Best(const std::vector<VkDisplayModePropertiesKHR>& modes, double asked)
    {
        const VkDisplayModePropertiesKHR* best = nullptr;
        const auto area = [](const VkDisplayModePropertiesKHR& mode) {
            return uint64_t(mode.parameters.visibleRegion.width) * mode.parameters.visibleRegion.height;
        };
        const auto off = [&](const VkDisplayModePropertiesKHR& mode) {
            return std::abs(mode.parameters.refreshRate / 1000.0 - asked);
        };
        for (const auto& mode : modes)
            if (!best || area(mode) > area(*best) || (area(mode) == area(*best) && off(mode) < off(*best)))
                best = &mode;
        return best;
    }
}

extern "C" int __wrap_sceVideoOutOpen(int user, int bus, int index, const void* parameters)
{
    const int handle = __real_sceVideoOutOpen(user, bus, index, parameters);
    if (handle >= 0) g_output.store(handle, std::memory_order_relaxed);
    return handle;
}

void ps5::display::Restore()
{
    // The faster output outlives the program that asked for it, and the driver
    // leaves it.
    const int output = g_output.load(std::memory_order_relaxed);
    if (output < 0 || !g_fast.exchange(false)) return;
    const int result = sceVideoOutConfigureOutput(output, kDefaultOutput, nullptr, nullptr, nullptr);
    LOGI("ps5: the display is put back to 59.94 Hz (%08X)", unsigned(result));
}

int ps5::display::Takes120()
{
    const int output = g_output.load(std::memory_order_relaxed);
    return output < 0 ? -1 : sceVideoOutIsOutputSupported(output, kFastOutput, nullptr, nullptr, nullptr) > 0;
}

bool ps5::display::Doubles() { return g_doubles.load(std::memory_order_relaxed); }

double ps5::display::RefreshHz() { return g_hz.load(std::memory_order_relaxed); }

VkSurfaceKHR ps5::display::CreateSurface(VkInstance instance, double asked, const char*& error)
{
    const auto displaysOf = Named<PFN_vkGetPhysicalDeviceDisplayPropertiesKHR>(instance, "vkGetPhysicalDeviceDisplayPropertiesKHR");
    const auto modesOf = Named<PFN_vkGetDisplayModePropertiesKHR>(instance, "vkGetDisplayModePropertiesKHR");
    const auto planesOf = Named<PFN_vkGetPhysicalDeviceDisplayPlanePropertiesKHR>(instance, "vkGetPhysicalDeviceDisplayPlanePropertiesKHR");
    const auto create = Named<PFN_vkCreateDisplayPlaneSurfaceKHR>(instance, "vkCreateDisplayPlaneSurfaceKHR");
    if (!displaysOf || !modesOf || !planesOf || !create) { error = "the driver has no VK_KHR_display"; return VK_NULL_HANDLE; }

    const auto devices = All<VkPhysicalDevice>([&](uint32_t* n, VkPhysicalDevice* out) {
        return vkEnumeratePhysicalDevices(instance, n, out);
    });
    // The driver switches the output as it lists the modes, wherever the
    // title's param.json declares 120 Hz, and leaves it there whichever mode
    // is then taken. So it is not to see that file unless 120 Hz is wanted.
    if (!FastAsked()) setenv("PS5_VIDEOOUT_PARAM_JSON", "/app0/none.json", 1);
    else asked = 119.88;
    error = "no device has a display";
    for (VkPhysicalDevice device : devices)
        for (const auto& display : All<VkDisplayPropertiesKHR>([&](uint32_t* n, VkDisplayPropertiesKHR* out) {
                 return displaysOf(device, n, out);
             }))
        {
            const auto modes = All<VkDisplayModePropertiesKHR>([&](uint32_t* n, VkDisplayModePropertiesKHR* out) {
                return modesOf(device, display.display, n, out);
            });
            const VkDisplayModePropertiesKHR* mode = Best(modes, asked);
            if (!mode) { error = "the display has no modes"; continue; }
            for (const auto& one : modes)
                LOGI("ps5: the display offers %ux%u at %.2f Hz%s", one.parameters.visibleRegion.width,
                     one.parameters.visibleRegion.height, one.parameters.refreshRate / 1000.0, &one == mode ? ", taken" : "");
            // Where the display's first plane is in the stack; it is the only one.
            const auto planes = All<VkDisplayPlanePropertiesKHR>([&](uint32_t* n, VkDisplayPlanePropertiesKHR* out) {
                return planesOf(device, n, out);
            });
            if (planes.empty()) { error = "the display has no plane"; continue; }

            VkDisplaySurfaceCreateInfoKHR info{ VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR };
            info.displayMode = mode->displayMode;
            info.planeIndex = 0;
            info.planeStackIndex = planes[0].currentStackIndex;
            info.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
            info.globalAlpha = 1.0f;
            info.alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
            info.imageExtent = mode->parameters.visibleRegion;
            VkSurfaceKHR surface = VK_NULL_HANDLE;
            if (const VkResult result = create(instance, &info, nullptr, &surface); result != VK_SUCCESS)
            {
                LOGW("ps5: vkCreateDisplayPlaneSurfaceKHR: %d", int(result));
                error = "the display would not take a surface";
                continue;
            }
            double hz = mode->parameters.refreshRate / 1000.0;
            const bool fast = hz > 100;
            g_fast.store(fast);
            if (fast)
            {
                // Two refreshes a picture: to the title, and to everything here
                // that paces it, that is the console's own 59.94 Hz.
                g_doubles.store(true);
                hz /= 2;
            }
            else if (FastAsked())
                LOGW("ps5: 120 Hz output was asked for and is not offered; the console's answer to it is %08X."
                     " The title's param.json has to declare it, and the screen to take it",
                     unsigned(g_output < 0 ? -1 : sceVideoOutIsOutputSupported(g_output, kFastOutput, nullptr, nullptr, nullptr)));
            g_hz.store(hz, std::memory_order_relaxed);
            LOGI("ps5: the display at %ux%u, %.2f pictures a second (%zu modes)", info.imageExtent.width, info.imageExtent.height,
                 hz, modes.size());
            error = nullptr;
            return surface;
        }
    return VK_NULL_HANDLE;
}
#endif  // MW2_PS5 && MW2_HAVE_VULKAN
