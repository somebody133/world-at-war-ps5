#include "shrink.h"

#ifdef MW2_HAVE_VULKAN
#include "sharpen.h"
#include "util.h"
#include "../../log.h"

namespace
{
    // One for every frame in flight: they are on one queue, and each waits
    // for the copy before it.
    struct Picture
    {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        uint32_t width = 0, height = 0;
        bool failed = false;
    } g_picture;

    bool Make(const vk::shrink::Draw& draw, uint32_t width, uint32_t height)
    {
        VkImageCreateInfo image{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        image.imageType = VK_IMAGE_TYPE_2D;
        image.format = vk::sharpen::kFrameFormat;
        image.extent = { width, height, 1 };
        image.mipLevels = image.arrayLayers = 1;
        image.samples = VK_SAMPLE_COUNT_1_BIT;
        image.tiling = VK_IMAGE_TILING_OPTIMAL;
        image.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (vkCreateImage(draw.device, &image, nullptr, &g_picture.image) != VK_SUCCESS) return false;
        VkMemoryRequirements needs{};
        vkGetImageMemoryRequirements(draw.device, g_picture.image, &needs);
        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(draw.physical, &memory);
        VkMemoryAllocateInfo allocate{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        allocate.allocationSize = needs.size;
        allocate.memoryTypeIndex = vk::util::FindMemory(memory, needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (allocate.memoryTypeIndex == UINT32_MAX ||
            vkAllocateMemory(draw.device, &allocate, nullptr, &g_picture.memory) != VK_SUCCESS ||
            vkBindImageMemory(draw.device, g_picture.image, g_picture.memory, 0) != VK_SUCCESS)
            return false;
        g_picture.width = width;
        g_picture.height = height;
        LOGI("vulkan: the picture is made %ux%u on its way to the display (MW2_PICTURE_LINES)", width, height);
        return true;
    }
}

VkImage vk::shrink::Record(const Draw& draw, uint32_t lines, uint32_t& width, uint32_t& height)
{
    const uint32_t shownWidth = uint32_t(draw.to.x - draw.from.x), shownHeight = uint32_t(draw.to.y - draw.from.y);
    if (g_picture.failed || !lines || lines >= draw.height || lines >= shownHeight || !shownWidth) return VK_NULL_HANDLE;
    const uint32_t across = uint32_t(uint64_t(shownWidth) * lines / shownHeight);
    if (!across) return VK_NULL_HANDLE;
    if (!g_picture.image || g_picture.width != across || g_picture.height != lines)
    {
        // The window keeps its size where this is asked for; another is made once.
        if (g_picture.image) { vkDeviceWaitIdle(draw.device); Destroy(draw.device); }
        if (!Make(draw, across, lines))
        {
            Destroy(draw.device);
            g_picture.failed = true;
            LOGW("vulkan: no room to make the picture %ux%u; it goes to the display as it is", across, lines);
            return VK_NULL_HANDLE;
        }
    }
    vk::util::Barrier(draw.commands, g_picture.image, VK_IMAGE_ASPECT_COLOR_BIT,
                      VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkImageBlit blit{};
    blit.srcSubresource = blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    blit.srcOffsets[1] = { int32_t(draw.width), int32_t(draw.height), 1 };
    blit.dstOffsets[1] = { int32_t(across), int32_t(lines), 1 };
    vkCmdBlitImage(draw.commands, draw.frame, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_picture.image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    vk::util::Barrier(draw.commands, g_picture.image, VK_IMAGE_ASPECT_COLOR_BIT,
                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    width = across;
    height = lines;
    return g_picture.image;
}

void vk::shrink::Destroy(VkDevice device)
{
    if (g_picture.image) vkDestroyImage(device, g_picture.image, nullptr);
    if (g_picture.memory) vkFreeMemory(device, g_picture.memory, nullptr);
    g_picture = {};
}
#endif
