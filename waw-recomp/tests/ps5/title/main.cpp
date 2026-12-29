// A title that tries the PlayStation 5's side of the port without the game: the
// runtime's own memory, display, controller and sound code (runtime/ps5/), and
// a picture of how each came out. It has nothing of the game in it.
//
// Hold Options for a second to end it. What it found goes to the kernel log and
// to waw-test-results.txt in the title's folder.
#include "checks.h"
#include "picture.h"

#include "runtime/ps5/ps5.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

extern "C" VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char* name);
// What runtime/ps5/display.cpp asks; there is no loader to give it.
extern "C" VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char* name)
{
    return vk_icdGetInstanceProcAddr(instance, name);
}

namespace
{
    using Clock = std::chrono::steady_clock;
    VkInstance g_instance = VK_NULL_HANDLE;

    template <typename Function>
    Function Named(const char* name) { return reinterpret_cast<Function>(vk_icdGetInstanceProcAddr(g_instance, name)); }
#define CALL(name) Named<PFN_##name>(#name)
}
// display.cpp calls this one by its own name.
extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkEnumeratePhysicalDevices(VkInstance instance, uint32_t* count, VkPhysicalDevice* devices)
{
    return Named<PFN_vkEnumeratePhysicalDevices>("vkEnumeratePhysicalDevices")(instance, count, devices);
}

namespace
{
    // The first call that failed, for the results: with no picture there is
    // nothing else to say it.
    std::string g_failed;
    bool Ok(VkResult result, const char* what)
    {
        if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR) return true;
        if (g_failed.empty()) g_failed = std::string(what) + ": " + std::to_string(int(result));
        std::fprintf(stderr, "test: FAILED: %s: %d\n", what, int(result));
        return false;
    }

    struct Screen
    {
        static constexpr uint32_t kFrames = 2;
        VkPhysicalDevice physical = VK_NULL_HANDLE;
        VkDevice device = VK_NULL_HANDLE;
        VkQueue queue = VK_NULL_HANDLE;
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        VkExtent2D extent{};
        std::string gpu;
        std::vector<VkImage> images;
        std::vector<VkImageView> views;
        std::vector<VkSemaphore> drawn;             // one an image: a present holds it until the image is shown
        VkSemaphore acquired[kFrames]{};
        VkFence done[kFrames]{};
        VkCommandBuffer commands[kFrames]{};

        PFN_vkWaitForFences waitForFences; PFN_vkResetFences resetFences; PFN_vkAcquireNextImageKHR acquire;
        PFN_vkBeginCommandBuffer begin; PFN_vkEndCommandBuffer end; PFN_vkCmdPipelineBarrier barrier;
        PFN_vkCmdBeginRendering beginRendering; PFN_vkCmdEndRendering endRendering;
        PFN_vkCmdClearAttachments clear; PFN_vkQueueSubmit submit; PFN_vkQueuePresentKHR present;

        bool Bring()
        {
            const char* instanceExtensions[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME };
            VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
            app.pApplicationName = "waw-ps5-test";
            app.apiVersion = VK_API_VERSION_1_3;
            VkInstanceCreateInfo instance{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
            instance.pApplicationInfo = &app;
            instance.enabledExtensionCount = 2;
            instance.ppEnabledExtensionNames = instanceExtensions;
            if (!Ok(CALL(vkCreateInstance)(&instance, nullptr, &g_instance), "vkCreateInstance")) return false;

            const char* why = nullptr;
            surface = ps5::display::CreateSurface(g_instance, 60.0, why);
            if (!surface) { g_failed = why; return false; }

            uint32_t count = 1;
            const VkResult found = vkEnumeratePhysicalDevices(g_instance, &count, &physical);
            if (found != VK_INCOMPLETE && !Ok(found, "vkEnumeratePhysicalDevices")) return false;
            VkPhysicalDeviceProperties properties{};
            CALL(vkGetPhysicalDeviceProperties)(physical, &properties);
            gpu = properties.deviceName;

            uint32_t families = 0;
            CALL(vkGetPhysicalDeviceQueueFamilyProperties)(physical, &families, nullptr);
            std::vector<VkQueueFamilyProperties> family(families);
            CALL(vkGetPhysicalDeviceQueueFamilyProperties)(physical, &families, family.data());
            uint32_t chosen = families;
            for (uint32_t i = 0; i < families && chosen == families; i++)
            {
                VkBool32 shows = VK_FALSE;
                CALL(vkGetPhysicalDeviceSurfaceSupportKHR)(physical, i, surface, &shows);
                if (shows && (family[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) chosen = i;
            }
            if (chosen == families) { g_failed = "no queue draws to the display"; return false; }

            const float priority = 1.0f;
            VkDeviceQueueCreateInfo queues{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
            queues.queueFamilyIndex = chosen;
            queues.queueCount = 1;
            queues.pQueuePriorities = &priority;
            VkPhysicalDeviceVulkan13Features features{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
            features.dynamicRendering = VK_TRUE;
            const char* deviceExtensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
            VkDeviceCreateInfo make{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &features };
            make.queueCreateInfoCount = 1;
            make.pQueueCreateInfos = &queues;
            make.enabledExtensionCount = 1;
            make.ppEnabledExtensionNames = deviceExtensions;
            if (!Ok(CALL(vkCreateDevice)(physical, &make, nullptr, &device), "vkCreateDevice")) return false;
            CALL(vkGetDeviceQueue)(device, chosen, 0, &queue);

            VkSurfaceCapabilitiesKHR caps{};
            if (!Ok(CALL(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)(physical, surface, &caps), "the surface's capabilities")) return false;
            extent = caps.currentExtent.width != UINT32_MAX ? caps.currentExtent : caps.maxImageExtent;
            uint32_t formats = 0;
            CALL(vkGetPhysicalDeviceSurfaceFormatsKHR)(physical, surface, &formats, nullptr);
            std::vector<VkSurfaceFormatKHR> format(formats);
            CALL(vkGetPhysicalDeviceSurfaceFormatsKHR)(physical, surface, &formats, format.data());
            if (!formats) { g_failed = "the display has no formats"; return false; }
            VkSurfaceFormatKHR use = format[0];
            for (const auto& f : format) if (f.format == VK_FORMAT_B8G8R8A8_UNORM) { use = f; break; }

            VkSwapchainCreateInfoKHR chain{ VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
            chain.surface = surface;
            chain.minImageCount = std::max(caps.minImageCount, 3u);
            chain.imageFormat = use.format;
            chain.imageColorSpace = use.colorSpace;
            chain.imageExtent = extent;
            chain.imageArrayLayers = 1;
            // What the runtime's presenter asks for as well.
            chain.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            chain.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
            chain.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
            chain.presentMode = VK_PRESENT_MODE_FIFO_KHR;
            chain.clipped = VK_TRUE;
            if (!Ok(CALL(vkCreateSwapchainKHR)(device, &chain, nullptr, &swapchain), "vkCreateSwapchainKHR")) return false;
            uint32_t made = 0;
            CALL(vkGetSwapchainImagesKHR)(device, swapchain, &made, nullptr);
            images.resize(made); views.resize(made); drawn.resize(made);
            CALL(vkGetSwapchainImagesKHR)(device, swapchain, &made, images.data());

            VkSemaphoreCreateInfo semaphore{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            VkFenceCreateInfo fence{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT };
            for (uint32_t i = 0; i < made; i++)
            {
                VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
                view.image = images[i];
                view.viewType = VK_IMAGE_VIEW_TYPE_2D;
                view.format = use.format;
                view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
                if (!Ok(CALL(vkCreateImageView)(device, &view, nullptr, &views[i]), "vkCreateImageView") ||
                    !Ok(CALL(vkCreateSemaphore)(device, &semaphore, nullptr, &drawn[i]), "vkCreateSemaphore")) return false;
            }
            VkCommandPoolCreateInfo pool{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                          VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, chosen };
            VkCommandPool commandPool = VK_NULL_HANDLE;
            if (!Ok(CALL(vkCreateCommandPool)(device, &pool, nullptr, &commandPool), "vkCreateCommandPool")) return false;
            VkCommandBufferAllocateInfo buffers{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, commandPool,
                                                 VK_COMMAND_BUFFER_LEVEL_PRIMARY, kFrames };
            if (!Ok(CALL(vkAllocateCommandBuffers)(device, &buffers, commands), "vkAllocateCommandBuffers")) return false;
            for (uint32_t i = 0; i < kFrames; i++)
                if (!Ok(CALL(vkCreateSemaphore)(device, &semaphore, nullptr, &acquired[i]), "vkCreateSemaphore") ||
                    !Ok(CALL(vkCreateFence)(device, &fence, nullptr, &done[i]), "vkCreateFence")) return false;

            waitForFences = CALL(vkWaitForFences); resetFences = CALL(vkResetFences); acquire = CALL(vkAcquireNextImageKHR);
            begin = CALL(vkBeginCommandBuffer); end = CALL(vkEndCommandBuffer); barrier = CALL(vkCmdPipelineBarrier);
            beginRendering = CALL(vkCmdBeginRendering); endRendering = CALL(vkCmdEndRendering);
            clear = CALL(vkCmdClearAttachments); submit = CALL(vkQueueSubmit); present = CALL(vkQueuePresentKHR);
            return true;
        }

        void Turn(VkCommandBuffer to, VkImage image, VkImageLayout from, VkImageLayout into)
        {
            const bool opening = from == VK_IMAGE_LAYOUT_UNDEFINED;
            VkImageMemoryBarrier turn{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            turn.srcAccessMask = opening ? 0 : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            turn.dstAccessMask = opening ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : 0;
            turn.oldLayout = from;
            turn.newLayout = into;
            turn.srcQueueFamilyIndex = turn.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            turn.image = image;
            turn.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            barrier(to, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                    opening ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &turn);
        }

        bool Show(const picture::State& state)
        {
            const uint32_t slot = uint32_t(state.frame % kFrames);
            if (!Ok(waitForFences(device, 1, &done[slot], VK_TRUE, 2000000000ull), "a frame's fence")) return false;
            uint32_t image = 0;
            if (!Ok(acquire(device, swapchain, 2000000000ull, acquired[slot], VK_NULL_HANDLE, &image), "vkAcquireNextImageKHR")) return false;
            resetFences(device, 1, &done[slot]);

            VkCommandBuffer to = commands[slot];
            VkCommandBufferBeginInfo once{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
            begin(to, &once);
            Turn(to, images[image], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo target{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
            target.imageView = views[image];
            target.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            target.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            target.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo pass{ VK_STRUCTURE_TYPE_RENDERING_INFO };
            pass.renderArea = { {}, extent };
            pass.layerCount = 1;
            pass.colorAttachmentCount = 1;
            pass.pColorAttachments = &target;
            beginRendering(to, &pass);
            picture::Draw(to, clear, extent, state);
            endRendering(to);
            Turn(to, images[image], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            if (!Ok(end(to), "vkEndCommandBuffer")) return false;

            const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            VkSubmitInfo work{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
            work.waitSemaphoreCount = 1; work.pWaitSemaphores = &acquired[slot]; work.pWaitDstStageMask = &stage;
            work.commandBufferCount = 1; work.pCommandBuffers = &to;
            work.signalSemaphoreCount = 1; work.pSignalSemaphores = &drawn[image];
            if (!Ok(submit(queue, 1, &work, done[slot]), "vkQueueSubmit")) return false;
            VkPresentInfoKHR out{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
            out.waitSemaphoreCount = 1; out.pWaitSemaphores = &drawn[image];
            out.swapchainCount = 1; out.pSwapchains = &swapchain; out.pImageIndices = &image;
            return Ok(present(queue, &out), "vkQueuePresentKHR");
        }
    };

    std::atomic<bool> g_tone{ false }, g_playing{ true };

    // The mixer's part: 5.1 blocks at its pace, a tone while the cross is held,
    // on the left, then the right, half a second each.
    void Mix()
    {
        std::vector<float> block(256 * 6);
        uint64_t at = 0;
        float level = 0;
        while (g_playing)
        {
            if (ps5::audio::QueuedFrames() >= 4) { std::this_thread::sleep_for(std::chrono::milliseconds(1)); continue; }
            std::fill(block.begin(), block.end(), 0.0f);
            for (int i = 0; i < 256; i++, at++)
            {
                level += ((g_tone ? 0.2f : 0.0f) - level) * 0.002f;     // no click at either end
                block[size_t(i) * 6 + (at / 24000 & 1)] = level * std::sin(float(at % 48000) * 440.0f * 6.2831853f / 48000.0f);
            }
            ps5::audio::Write(block.data(), 256);
        }
    }

    void Write(const std::vector<picture::Line>& lines)
    {
        std::FILE* file = std::fopen("/app0/waw-test-results.txt", "wb");
        if (!file) return;
        for (const auto& line : lines)
            std::fprintf(file, "%s %s\n", line.state == 1 ? "ok    " : line.state == 2 ? "FAILED" : "      ", line.text.c_str());
        std::fclose(file);
    }

    std::string Printed(const char* format, double a, double b = 0)
    {
        char text[120];
        std::snprintf(text, sizeof text, format, a, b);
        return text;
    }
}

int main()
{
    ps5::process::Begin();
    picture::State state;
    Write({ { "started, and nothing after this: it ended in the memory checks", 0 } });
    checks::Run(state.lines);

    // Written before each step that could end the title, so that what is left
    // in the folder says how far it came.
    state.lines.push_back({ "started the display, and nothing after this", 0 });
    Write(state.lines);
    state.lines.pop_back();
    Screen screen;
    const bool shown = screen.Bring();
    state.lines.push_back({ shown ? "DISPLAY " + std::to_string(screen.extent.width) + "X" + std::to_string(screen.extent.height) +
                                        Printed(" AT %.2f HZ", ps5::display::RefreshHz())
                                  : "DISPLAY: " + g_failed,
                            shown && screen.extent.height == 2160 ? 1 : 2 });
    if (shown) std::fprintf(stderr, "test: %s, %zu images\n", screen.gpu.c_str(), screen.images.size());

    const bool sound = ps5::audio::Open();
    state.lines.push_back({ sound ? "SOUND OPEN: HOLD CROSS FOR A TONE" : "SOUND", sound ? 1 : 2 });
    const size_t pace = state.lines.size();
    state.lines.push_back({ "MEASURING THE FRAME RATE", 0 });
    state.lines.push_back({ "L2 AND R2 RUMBLE. HOLD OPTIONS TO END", 0 });
    Write(state.lines);
    if (!shown) return 1;

    std::thread mixer(Mix);
    auto second = Clock::now(), last = second, held = second;
    uint64_t counted = 0, late = 0, lateInAll = 0;
    double longest = 0;
    int seconds = 0;
    while (screen.Show(state))
    {
        state.frame++;
        const auto now = Clock::now();
        const double took = std::chrono::duration<double, std::milli>(now - last).count();
        last = now;
        counted++;
        longest = std::max(longest, took);
        if (took > 25) late++;      // a blank missed, at 60 a second
        if (const double span = std::chrono::duration<double>(now - second).count(); span >= 1.0)
        {
            const double rate = double(counted) / span;
            // The first second has the start in it.
            if (seconds++) lateInAll += late;
            state.lines[pace] = { Printed("%.1f FRAMES A SECOND, LONGEST %.1f MS", rate, longest) + ", " + std::to_string(lateInAll) + " LATE",
                                  rate > 59 && rate < 61 && !late ? 1 : 2 };
            if (seconds == 10) { std::fprintf(stderr, "test: %s\n", state.lines[pace].text.c_str()); Write(state.lines); }
            second = now;
            counted = late = 0;
            longest = 0;
        }

        ps5::input::Pad pad;
        state.connected = ps5::input::Poll(0, pad);
        state.buttons = pad.buttons;
        const auto unit = [](int16_t v) { return float(v) / 32768.0f; };
        state.left[0] = unit(pad.leftX); state.left[1] = unit(pad.leftY);
        state.right[0] = unit(pad.rightX); state.right[1] = unit(pad.rightY);
        state.triggers[0] = pad.leftTrigger / 255.0f; state.triggers[1] = pad.rightTrigger / 255.0f;
        ps5::input::Rumble(0, uint16_t(pad.leftTrigger << 8), uint16_t(pad.rightTrigger << 8));
        g_tone = pad.buttons & 0x1000;
        if (!(pad.buttons & 0x0010)) held = now;
        if (now - held > std::chrono::seconds(1)) break;
    }
    if (!g_failed.empty()) state.lines.push_back({ g_failed, 2 });
    if (sound) state.lines.push_back({ std::to_string(ps5::audio::Underruns()) + " GAPS IN THE SOUND", ps5::audio::Underruns() ? 2 : 1 });
    Write(state.lines);
    ps5::input::Rumble(0, 0, 0);
    g_playing = false;
    mixer.join();
    ps5::audio::Close();
    return 0;
}
