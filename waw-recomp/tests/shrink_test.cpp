// The picture made smaller on its way to the display (gpu/vulkan/shrink.h), on
// whichever Vulkan device is here: a coloured frame arrives whole and in its
// place, a fine pattern averaged, and nothing is made where nothing is asked.
#include "runtime/gpu/vulkan/shrink.h"
#include "runtime/gpu/vulkan/util.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

int main()
{
    VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo make{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    make.pApplicationInfo = &app;
    VkInstance instance;
    uint32_t count = 1;
    VkPhysicalDevice physical;
    if (vkCreateInstance(&make, nullptr, &instance) != VK_SUCCESS || vkEnumeratePhysicalDevices(instance, &count, &physical) < 0 || !count)
    {
        std::puts("shrink_test: no Vulkan device here");
        return 0;
    }
    const float one = 1;
    VkDeviceQueueCreateInfo queues{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    queues.queueCount = 1;
    queues.pQueuePriorities = &one;
    VkDeviceCreateInfo with{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    with.queueCreateInfoCount = 1;
    with.pQueueCreateInfos = &queues;
    VkDevice device;
    assert(vkCreateDevice(physical, &with, nullptr, &device) == VK_SUCCESS);
    VkQueue queue;
    vkGetDeviceQueue(device, 0, 0, &queue);
    VkPhysicalDeviceMemoryProperties memory;
    vkGetPhysicalDeviceMemoryProperties(physical, &memory);
    const auto allocate = [&](const VkMemoryRequirements& needs, VkMemoryPropertyFlags want) {
        VkMemoryAllocateInfo info{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        info.allocationSize = needs.size;
        info.memoryTypeIndex = vk::util::FindMemory(memory, needs.memoryTypeBits, want);
        VkDeviceMemory out;
        assert(vkAllocateMemory(device, &info, nullptr, &out) == VK_SUCCESS);
        return out;
    };
    constexpr uint32_t kWidth = 2560, kHeight = 1440;
    VkBufferCreateInfo buffer{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    buffer.size = kWidth * kHeight * 4;
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer staging;
    vkCreateBuffer(device, &buffer, nullptr, &staging);
    VkMemoryRequirements needs;
    vkGetBufferMemoryRequirements(device, staging, &needs);
    const VkDeviceMemory held = allocate(needs, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    vkBindBufferMemory(device, staging, held, 0);
    uint8_t* bytes;
    vkMapMemory(device, held, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&bytes));
    // Red to the left, green to the right, and a line of each in the blue.
    for (uint32_t y = 0; y < kHeight; y++)
        for (uint32_t x = 0; x < kWidth; x++)
        {
            uint8_t* p = bytes + (y * kWidth + x) * 4;
            p[0] = x < kWidth / 2 ? 200 : 0; p[1] = x < kWidth / 2 ? 0 : 200; p[2] = y & 1 ? 255 : 0; p[3] = 255;
        }
    VkImageCreateInfo image{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = VK_FORMAT_R8G8B8A8_UNORM;
    image.extent = { kWidth, kHeight, 1 };
    image.mipLevels = image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImage frame;
    vkCreateImage(device, &image, nullptr, &frame);
    vkGetImageMemoryRequirements(device, frame, &needs);
    vkBindImageMemory(device, frame, allocate(needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0);

    VkCommandPoolCreateInfo pools{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    pools.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool;
    vkCreateCommandPool(device, &pools, nullptr, &pool);
    VkCommandBufferAllocateInfo from{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    from.commandPool = pool;
    from.commandBufferCount = 1;
    VkCommandBuffer commands;
    vkAllocateCommandBuffers(device, &from, &commands);
    VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    vkBeginCommandBuffer(commands, &begin);
    const auto barrier = [&](VkImage which, VkImageLayout was, VkImageLayout is) {
        vk::util::Barrier(commands, which, VK_IMAGE_ASPECT_COLOR_BIT, was, is, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                          VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    };
    VkBufferImageCopy copy{};
    copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    copy.imageExtent = { kWidth, kHeight, 1 };
    barrier(frame, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdCopyBufferToImage(commands, staging, frame, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    barrier(frame, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

    vk::shrink::Draw draw{ physical, device, commands, frame, kWidth, kHeight, { 0, 0, 0 }, { 3840, 2160, 1 } };
    uint32_t width = 0, height = 0;
    assert(!vk::shrink::Record(draw, 0, width, height) && !vk::shrink::Record(draw, 1440, width, height));
    draw.to = { 1920, 1080, 1 };          // the display is no taller
    assert(!vk::shrink::Record(draw, 1080, width, height));
    draw.to = { 3840, 2160, 1 };
    const VkImage small = vk::shrink::Record(draw, 1080, width, height);
    assert(small && width == 1920 && height == 1080);
    assert(vk::shrink::Record(draw, 1080, width, height) == small);    // the next frame's
    copy.imageExtent = { width, height, 1 };
    vkCmdCopyImageToBuffer(commands, small, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging, 1, &copy);
    vkEndCommandBuffer(commands);
    VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    assert(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE) == VK_SUCCESS && vkQueueWaitIdle(queue) == VK_SUCCESS);
    double blue = 0;
    for (uint32_t y = 0; y < height; y++)
        for (uint32_t x = 0; x < width; x++)
        {
            const uint8_t* p = bytes + (y * width + x) * 4;
            assert(p[3] == 255);
            if (x < width / 2 - 1) assert(p[0] == 200 && p[1] == 0);
            if (x > width / 2) assert(p[0] == 0 && p[1] == 200);
            blue += p[2];
        }
    blue /= double(width) * height;
    assert(blue > 100 && blue < 155);
    vk::shrink::Destroy(device);
    std::puts("shrink_test: ok");
}
