#pragma once
// The frame between two of the title's, for a 120 Hz output (ps5/frame_gen.h):
// from the finished pictures alone, by AMD FSR 3's frame interpolation or by
// Lossless Scaling's shaders out of the player's own Lossless.dll. Both are
// other projects' work (third_party/framegen/); this gives them the title's
// frames and times what they cost.
#if defined(MW2_PS5) && defined(MW2_HAVE_VULKAN)
#include <cstdint>
#include <string>
#include <vulkan/vulkan.h>
#include "../../ps5/frame_gen.h"

namespace vk::frame_maker
{
    struct Draw
    {
        VkPhysicalDevice physical;
        VkDevice device;
        VkCommandBuffer commands;
        uint32_t slot;                // the presenter's frame in flight, its last one done
        VkImage frame;                // the title's, TRANSFER_SRC, and left so
        // The same before the title drew its 2D over it, or null. Then the
        // frame is made from these, and the finished frame's 2D laid over it:
        // a gauge or a word that stands still over a moving scene would
        // otherwise be moved with it.
        VkImage bare;
        uint32_t width, height;       // its size
        uint32_t lines;               // the lines it is shown with, 0 for its own
        bool follows;                 // straight after the last one given
    };
    struct Frames
    {
        VkImage real = VK_NULL_HANDLE;    // the title's frame, TRANSFER_SRC
        VkImage made = VK_NULL_HANDLE;    // the one between it and the last, or null
        uint32_t width = 0, height = 0;
    };
    // The title's next frame. False where it cannot be done at all, and then
    // nothing was recorded; the log says why, once. The images are good until
    // two more frames were given.
    bool Record(ps5::frame_gen::Maker maker, const Draw& draw, Frames& out);

    // How many frames may be in flight at once.
    constexpr uint32_t kSlots = 4;

    // Called with each made frame's GPU time, in milliseconds.
    void OnTime(void (*told)(double ms));

    // What Lossless Scaling's shaders ask of a device, for its creation;
    // `next` is what the chain had.
    void* Features(VkPhysicalDevice physical, void* next);

    // With the device idle.
    void Destroy();
}
#endif
