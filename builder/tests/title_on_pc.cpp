// title/main.cpp on a PC's Vulkan driver with the validation layer: stand-ins for what the console gives it, and the
// picture that was on the display when it was shown, read back from the display's own image.
//   PICTURE=picture.ppm title-on-pc      (BUILDER_FOLDER, given when it is compiled, has the kit in builder/)
#include <vulkan/vulkan.h>
#include "runtime/ps5/ps5.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <unistd.h>
#include <vector>

namespace
{
    constexpr uint32_t kWidth = 3840, kHeight = 2160;
    PFN_vkGetInstanceProcAddr g_real;
    VkInstance g_instance;
    VkPhysicalDevice g_physical;
    VkDevice g_device;
    std::vector<VkImage> g_images;
    VkFormat g_format;
    int g_frames, g_complaints;

    template <typename F> F Real(const char* name) { return reinterpret_cast<F>(g_real(g_instance, name)); }
#define REAL(name) Real<PFN_##name>(#name)

    VkBool32 VKAPI_CALL Said(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void*)
    {
        g_complaints++;
        std::printf("validation: %s\n", data->pMessage);
        return VK_FALSE;
    }
    VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo* given, const VkAllocationCallbacks* a, VkInstance* out)
    {
        const char* extensions[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME, VK_EXT_DEBUG_UTILS_EXTENSION_NAME };
        const char* layers[] = { "VK_LAYER_KHRONOS_validation" };
        VkDebugUtilsMessengerCreateInfoEXT listen{ VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
        listen.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        listen.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
        listen.pfnUserCallback = Said;
        VkInstanceCreateInfo info = *given;
        info.enabledExtensionCount = 3, info.ppEnabledExtensionNames = extensions;
        info.enabledLayerCount = 1, info.ppEnabledLayerNames = layers;
        const VkResult result = REAL(vkCreateInstance)(&info, a, out);
        if (result != VK_SUCCESS) return result;
        g_instance = *out;
        VkDebugUtilsMessengerEXT messenger;
        return REAL(vkCreateDebugUtilsMessengerEXT)(g_instance, &listen, nullptr, &messenger);
    }
    VkResult VKAPI_CALL Capabilities(VkPhysicalDevice physical, VkSurfaceKHR surface, VkSurfaceCapabilitiesKHR* caps)
    {
        const VkResult result = REAL(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)(physical, surface, caps);
        g_physical = physical;
        caps->currentExtent = { kWidth, kHeight };
        return result;
    }
    VkResult VKAPI_CALL CreateSwapchain(VkDevice device, const VkSwapchainCreateInfoKHR* given, const VkAllocationCallbacks* a, VkSwapchainKHR* out)
    {
        VkSwapchainCreateInfoKHR info = *given;
        info.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        g_format = info.imageFormat;
        const VkResult result = REAL(vkCreateSwapchainKHR)(device, &info, a, out);
        g_device = device;
        uint32_t count = 0;
        REAL(vkGetSwapchainImagesKHR)(device, *out, &count, nullptr);
        g_images.resize(count);
        REAL(vkGetSwapchainImagesKHR)(device, *out, &count, g_images.data());
        return result;
    }
    void Save(VkQueue queue, VkImage image)
    {
        VkBufferCreateInfo make{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        make.size = VkDeviceSize(kWidth) * kHeight * 4, make.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VkBuffer buffer; VkDeviceMemory memory; VkMemoryRequirements needs; VkPhysicalDeviceMemoryProperties has; void* data;
        REAL(vkCreateBuffer)(g_device, &make, nullptr, &buffer);
        REAL(vkGetBufferMemoryRequirements)(g_device, buffer, &needs);
        REAL(vkGetPhysicalDeviceMemoryProperties)(g_physical, &has);
        uint32_t type = 0;
        while (!(needs.memoryTypeBits >> type & 1) || (has.memoryTypes[type].propertyFlags & 6) != 6) type++;
        VkMemoryAllocateInfo allocate{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, needs.size, type };
        REAL(vkAllocateMemory)(g_device, &allocate, nullptr, &memory);
        REAL(vkBindBufferMemory)(g_device, buffer, memory, 0);
        VkCommandPoolCreateInfo poolInfo{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        VkCommandPool pool; VkCommandBuffer to;
        REAL(vkCreateCommandPool)(g_device, &poolInfo, nullptr, &pool);
        VkCommandBufferAllocateInfo one{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
        REAL(vkAllocateCommandBuffers)(g_device, &one, &to);
        VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        REAL(vkBeginCommandBuffer)(to, &begin);
        VkImageMemoryBarrier turn{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                                   VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
                                   image, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        REAL(vkCmdPipelineBarrier)(to, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &turn);
        VkBufferImageCopy all{};
        all.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, all.imageExtent = { kWidth, kHeight, 1 };
        REAL(vkCmdCopyImageToBuffer)(to, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &all);
        std::swap(turn.oldLayout, turn.newLayout);
        turn.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT, turn.dstAccessMask = 0;
        REAL(vkCmdPipelineBarrier)(to, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &turn);
        REAL(vkEndCommandBuffer)(to);
        VkSubmitInfo work{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        work.commandBufferCount = 1, work.pCommandBuffers = &to;
        REAL(vkQueueSubmit)(queue, 1, &work, VK_NULL_HANDLE);
        REAL(vkQueueWaitIdle)(queue);
        REAL(vkMapMemory)(g_device, memory, 0, VK_WHOLE_SIZE, 0, &data);
        const bool redFirst = g_format == VK_FORMAT_R8G8B8A8_UNORM || g_format == VK_FORMAT_R8G8B8A8_SRGB;
        std::FILE* file = std::fopen(std::getenv("PICTURE"), "wb");
        std::fprintf(file, "P6\n%u %u\n255\n", kWidth, kHeight);
        const auto* p = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < size_t(kWidth) * kHeight; i++, p += 4) { std::fputc(p[redFirst ? 0 : 2], file); std::fputc(p[1], file); std::fputc(p[redFirst ? 2 : 0], file); }
        std::fclose(file);
        REAL(vkDestroyCommandPool)(g_device, pool, nullptr);
        REAL(vkDestroyBuffer)(g_device, buffer, nullptr);
        REAL(vkFreeMemory)(g_device, memory, nullptr);
    }
    VkResult VKAPI_CALL Present(VkQueue queue, const VkPresentInfoKHR* info)
    {
        if (++g_frames == 6) Save(queue, g_images[info->pImageIndices[0]]);
        return REAL(vkQueuePresentKHR)(queue, info);
    }
}

extern "C" VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char* name)
{
    if (!g_real) g_real = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(dlopen("libvulkan.so.1", RTLD_NOW), "vkGetInstanceProcAddr"));
#define MINE(theirs, ours) if (!std::strcmp(name, #theirs)) return reinterpret_cast<PFN_vkVoidFunction>(ours)
    MINE(vkCreateInstance, CreateInstance); MINE(vkGetPhysicalDeviceSurfaceCapabilitiesKHR, Capabilities);
    MINE(vkCreateSwapchainKHR, CreateSwapchain); MINE(vkQueuePresentKHR, Present);
    return g_real(instance, name);
}
extern "C" int sceSystemServiceHideSplashScreen() { return 0; }
extern "C" int sceSystemServiceLoadExec(const char*, const char* const*) { return 0; }
// main returns here, which on the console it does not.
struct Verdict
{
    ~Verdict()
    {
        std::printf("%d frames, %d complaints of the validation layer\n", g_frames, g_complaints);
        std::fflush(nullptr);
        _exit(g_frames < 30 || g_complaints);
    }
} g_verdict;
namespace ps5::display
{
    VkSurfaceKHR CreateSurface(VkInstance instance, double, const char*& why)
    {
        VkHeadlessSurfaceCreateInfoEXT info{ VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT };
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        if (REAL(vkCreateHeadlessSurfaceEXT)(instance, &info, nullptr, &surface) != VK_SUCCESS) why = "no headless surface";
        return surface;
    }
    double RefreshHz() { return 60; }
}
// Cross at the notice, and Circle to leave once the pages after it were on.
bool ps5::input::Poll(uint32_t, Pad& pad) { pad.buttons = g_frames == 10 ? 0x1000 : g_frames >= 30 ? 0x2000 : 0; return true; }
