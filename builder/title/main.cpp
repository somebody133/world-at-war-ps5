// The builder as a PS5 title. Put in the game's folder it is what starts there;
// a finished build puts the game in its place (core/build.h).
//
// The Vulkan part is waw-recomp's PS5 test title's (tests/ps5/title/main.cpp),
// and the display and the controller are that port's runtime/ps5/.
#include "screens.h"

#include <vulkan/vulkan.h>
#include "runtime/ps5/ps5.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
#include <vector>

extern "C"
{
    int sceSystemServiceHideSplashScreen(void);
    int sceSystemServiceLoadExec(const char* path, const char* const* argv);
}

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
    // The first call that failed, for the log: with no picture there is nothing else to say it.
    std::string g_failed;
    bool Ok(VkResult result, const char* what)
    {
        if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR) return true;
        if (g_failed.empty()) g_failed = std::string(what) + ": " + std::to_string(int(result));
        std::fprintf(stderr, "builder: FAILED: %s: %d\n", what, int(result));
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
        std::vector<VkImage> images;
        std::vector<VkSemaphore> drawn;             // one an image: a present holds it until the image is shown
        VkSemaphore acquired[kFrames]{};
        VkFence done[kFrames]{};
        VkCommandBuffer commands[kFrames]{};
        uint64_t frame = 0;
        VkBuffer pictures[kFrames]{};               // the picture as the processor drew it, one for each frame under way
        void* mapped[kFrames]{};
        uint64_t holds[kFrames]{};                  // which drawing is in it
        bool redFirst = false;                      // the display's order of the colours
        Canvas canvas;
        Pen shown;
        uint64_t drawing = 0;

        PFN_vkWaitForFences waitForFences; PFN_vkResetFences resetFences; PFN_vkAcquireNextImageKHR acquire;
        PFN_vkBeginCommandBuffer begin; PFN_vkEndCommandBuffer end; PFN_vkCmdPipelineBarrier barrier;
        PFN_vkCmdCopyBufferToImage copy; PFN_vkQueueSubmit submit; PFN_vkQueuePresentKHR present;

        bool Bring()
        {
            const char* instanceExtensions[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME };
            VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
            app.pApplicationName = "port-builder";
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
            std::fprintf(stderr, "builder: %s\n", properties.deviceName);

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
            const char* deviceExtensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
            VkDeviceCreateInfo make{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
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
            redFirst = use.format == VK_FORMAT_R8G8B8A8_UNORM || use.format == VK_FORMAT_R8G8B8A8_SRGB;
            if (!redFirst && use.format != VK_FORMAT_B8G8R8A8_UNORM && use.format != VK_FORMAT_B8G8R8A8_SRGB)
            {
                g_failed = "the display's format is " + std::to_string(int(use.format));
                return false;
            }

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
            images.resize(made); drawn.resize(made);
            CALL(vkGetSwapchainImagesKHR)(device, swapchain, &made, images.data());

            VkSemaphoreCreateInfo semaphore{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            VkFenceCreateInfo fence{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT };
            for (uint32_t i = 0; i < made; i++)
            {
                if (!Ok(CALL(vkCreateSemaphore)(device, &semaphore, nullptr, &drawn[i]), "vkCreateSemaphore")) return false;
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

            canvas.width = int(extent.width);
            canvas.height = int(extent.height);
            for (uint32_t i = 0; i < kFrames; i++) if (!Reserve(i)) return false;

            waitForFences = CALL(vkWaitForFences); resetFences = CALL(vkResetFences); acquire = CALL(vkAcquireNextImageKHR);
            begin = CALL(vkBeginCommandBuffer); end = CALL(vkEndCommandBuffer); barrier = CALL(vkCmdPipelineBarrier);
            copy = CALL(vkCmdCopyBufferToImage); submit = CALL(vkQueueSubmit); present = CALL(vkQueuePresentKHR);
            return true;
        }

        // Memory the processor writes and the copy reads, for one picture.
        bool Reserve(uint32_t slot)
        {
            VkBufferCreateInfo buffer{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
            buffer.size = VkDeviceSize(extent.width) * extent.height * 4;
            buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            if (!Ok(CALL(vkCreateBuffer)(device, &buffer, nullptr, &pictures[slot]), "vkCreateBuffer")) return false;
            VkMemoryRequirements needs{};
            CALL(vkGetBufferMemoryRequirements)(device, pictures[slot], &needs);
            VkPhysicalDeviceMemoryProperties has{};
            CALL(vkGetPhysicalDeviceMemoryProperties)(physical, &has);
            constexpr VkMemoryPropertyFlags kWanted = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            uint32_t type = 0;
            while (type < has.memoryTypeCount && !((needs.memoryTypeBits >> type & 1) && (has.memoryTypes[type].propertyFlags & kWanted) == kWanted)) type++;
            if (type == has.memoryTypeCount) { g_failed = "no memory for the picture"; return false; }
            VkMemoryAllocateInfo allocate{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, needs.size, type };
            VkDeviceMemory memory = VK_NULL_HANDLE;
            return Ok(CALL(vkAllocateMemory)(device, &allocate, nullptr, &memory), "vkAllocateMemory") &&
                   Ok(CALL(vkBindBufferMemory)(device, pictures[slot], memory, 0), "vkBindBufferMemory") &&
                   Ok(CALL(vkMapMemory)(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped[slot]), "vkMapMemory");
        }

        void Turn(VkCommandBuffer to, VkImage image, VkImageLayout from, VkImageLayout into)
        {
            const bool opening = from == VK_IMAGE_LAYOUT_UNDEFINED;
            VkImageMemoryBarrier turn{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            turn.srcAccessMask = opening ? 0 : VK_ACCESS_TRANSFER_WRITE_BIT;
            turn.dstAccessMask = opening ? VK_ACCESS_TRANSFER_WRITE_BIT : 0;
            turn.oldLayout = from;
            turn.newLayout = into;
            turn.srcQueueFamilyIndex = turn.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            turn.image = image;
            turn.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            barrier(to, VK_PIPELINE_STAGE_TRANSFER_BIT,
                    opening ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &turn);
        }

        bool Show(Screens& screens)
        {
            const uint32_t slot = uint32_t(frame++ % kFrames);
            if (!Ok(waitForFences(device, 1, &done[slot], VK_TRUE, 2000000000ull), "a frame's fence")) return false;
            uint32_t image = 0;
            if (!Ok(acquire(device, swapchain, 2000000000ull, acquired[slot], VK_NULL_HANDLE, &image), "vkAcquireNextImageKHR")) return false;
            resetFences(device, 1, &done[slot]);

            // A page is drawn when something on it changed, and copied to the display every frame.
            Pen pen;
            screens.Draw(pen);
            if (!drawing || !(pen == shown))
            {
                pen.Draw(canvas);
                shown = std::move(pen);
                drawing++;
                if (redFirst) for (uint32_t& p : canvas.pixels) p = (p & 0xFF00FF00u) | (p >> 16 & 0xFF) | (p & 0xFF) << 16;
            }
            if (holds[slot] != drawing)
            {
                std::memcpy(mapped[slot], canvas.pixels.data(), canvas.pixels.size() * sizeof canvas.pixels[0]);
                holds[slot] = drawing;
            }

            VkCommandBuffer to = commands[slot];
            VkCommandBufferBeginInfo once{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
            begin(to, &once);
            Turn(to, images[image], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkBufferImageCopy all{};
            all.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            all.imageExtent = { extent.width, extent.height, 1 };
            copy(to, pictures[slot], images[image], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &all);
            Turn(to, images[image], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            if (!Ok(end(to), "vkEndCommandBuffer")) return false;

            const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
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
}

namespace
{
    constexpr const char* kVersion = "1.0 (build 31)";
#ifndef BUILDER_FOLDER
#define BUILDER_FOLDER "/app0"
#endif
    constexpr const char* kLog = BUILDER_FOLDER "/builder-log.txt";

    // Where the player put the title's folder, which the title itself only knows as /app0: the console may say
    // which folder that was made from. Without it, the place the README names.
    std::string FolderShown()
    {
        std::string id;
        if (std::FILE* file = std::fopen(BUILDER_FOLDER "/sce_sys/param.json", "r"))
        {
            char text[8192];
            const std::string all(text, std::fread(text, 1, sizeof text, file));
            std::fclose(file);
            const size_t name = all.find("\"titleId\""), from = name == all.npos ? name : all.find('"', all.find(':', name));
            if (from != all.npos) id = all.substr(from + 1, all.find('"', from + 1) - from - 1);
        }
        if (id.empty()) return BUILDER_FOLDER;
#ifdef __FreeBSD__
        // Room to spare: the console's own idea of the structure is what counts.
        alignas(struct statfs) static char room[sizeof(struct statfs) + 4096];
        auto* mount = reinterpret_cast<struct statfs*>(room);
        const int file = open(BUILDER_FOLDER, O_RDONLY | O_DIRECTORY);
        const int result = file < 0 ? -1 : _fstatfs(file, mount);
        if (file >= 0) close(file);
        const std::string from = result == 0 ? std::string(mount->f_mntfromname, strnlen(mount->f_mntfromname, sizeof mount->f_mntfromname)) : "";
        std::fprintf(stderr, "builder: this folder is mounted from \"%s\"\n", from.c_str());
        if ((from.starts_with("/data/") || from.starts_with("/mnt/")) && from.ends_with("/" + id)) return from;
#endif
        return "/data/homebrew/" + id;
    }

    // Returning from main or exit() is a crash to the console: the shell is
    // asked instead, and closes the title in its time. The link sends every
    // exit here (--wrap=exit).
    [[noreturn]] void End()
    {
        std::fflush(nullptr);
        sceSystemServiceLoadExec("exit", nullptr);
        for (;;) usleep(100000);
    }
}

extern "C"
{
    [[noreturn]] void __wrap_exit(int) { End(); }
    [[noreturn]] void __wrap__exit(int) { End(); }
    void catchReturnFromMain(int) { End(); }
}

int main()
{
    // A title may not dup2, so it is the stream that is replaced.
    if (std::FILE* log = std::fopen(kLog, "w")) { std::setvbuf(log, nullptr, _IOLBF, 1 << 14); stderr = log; }
    sceSystemServiceHideSplashScreen();
    std::fprintf(stderr, "builder: version %s started, %ld processors\n", kVersion, sysconf(_SC_NPROCESSORS_ONLN));

    // param.json declares 120 Hz for the game (attribute3), and the driver would switch the console to it for this
    // screen too: it is shown no declaration here.
    setenv("PS5_VIDEOOUT_PARAM_JSON", BUILDER_FOLDER "/builder/no-param.json", 1);

    Screen screen;
    if (!screen.Bring()) { std::fprintf(stderr, "builder: no picture: %s\n", g_failed.c_str()); return 1; }
    std::fprintf(stderr, "builder: %ux%u at %.2f Hz\n", screen.extent.width, screen.extent.height, ps5::display::RefreshHz());

    // A title has thirteen processors: one is left for this screen and the system's part in it.
    Places places{ BUILDER_FOLDER, BUILDER_FOLDER "/builder", { BUILDER_FOLDER }, 12 };       // an image is looked for in the title's own folder and on USB drives, nowhere else
    for (char i = '0'; i < '8'; i++) places.search.push_back(std::string("/mnt/usb") + i);
    places.shown = FolderShown();
    std::fprintf(stderr, "builder: this folder is shown as %s\n", places.shown.c_str());
    Screens screens(places);
    ps5::input::Pad pad;
    while (screens.Update(ps5::input::Poll(0, pad) ? pad.buttons : 0))
        if (!screen.Show(screens)) { std::fprintf(stderr, "builder: %s\n", g_failed.c_str()); break; }

    if (screens.Play())
    {
        // Taken, this returns, and the shell puts the game in this one's place in its own time.
        const char* const none[] = { nullptr };
        std::fprintf(stderr, "builder: starting the game: %08X\n", unsigned(sceSystemServiceLoadExec("/app0/eboot.bin", none)));
        for (int tenths = 0; tenths < 300; tenths++) usleep(100000);
    }
    return 0;
}
