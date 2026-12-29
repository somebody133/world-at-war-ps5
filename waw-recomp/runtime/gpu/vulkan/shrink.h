#pragma once
// MW2_PICTURE_LINES=<n>: the finished picture is made n lines tall on its way
// to a taller window, which shows it enlarged as any picture of that size.
// What the PlayStation 5's 1080p is: the title's 1280x720 frame has no whole
// number of times that comes to 1080 lines, so it is drawn at twice its size
// and shrunk.
#ifdef MW2_HAVE_VULKAN
#include <cstdint>
#include <vulkan/vulkan.h>

namespace vk::shrink
{
    struct Draw
    {
        VkPhysicalDevice physical;
        VkDevice device;
        VkCommandBuffer commands;
        VkImage frame;                // TRANSFER_SRC, and left so
        uint32_t width, height;       // its size
        VkOffset3D from, to;          // its place on the target
    };
    // The picture made smaller, for the caller's copy in place of the frame:
    // TRANSFER_SRC, `width` by `height`. Null, with nothing recorded, where
    // none is asked for, where it would be no smaller, or where there is no
    // room for it: the caller copies the frame.
    VkImage Record(const Draw& draw, uint32_t lines, uint32_t& width, uint32_t& height);
    void Destroy(VkDevice device);   // with the device idle
}
#endif
