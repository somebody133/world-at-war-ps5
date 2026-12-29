// The picture on a PC, into a PPM: any Vulkan 1.3 driver, no display.
#include "picture.h"
#include <cstdio>
#include <cstdlib>
#define OK(x) do { if ((x) != VK_SUCCESS) { std::fprintf(stderr, "failed: %s\n", #x); std::exit(1); } } while (0)

int main(int argc, char** argv)
{
    const VkExtent2D size{ 3840, 2160 };
    VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO }; app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ii{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO }; ii.pApplicationInfo = &app;
    VkInstance instance; OK(vkCreateInstance(&ii, nullptr, &instance));
    uint32_t n = 1; VkPhysicalDevice gpu; vkEnumeratePhysicalDevices(instance, &n, &gpu);
    const float one = 1;
    VkDeviceQueueCreateInfo qi{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO }; qi.queueCount = 1; qi.pQueuePriorities = &one;
    VkPhysicalDeviceVulkan13Features f{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES }; f.dynamicRendering = VK_TRUE;
    VkDeviceCreateInfo di{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f }; di.queueCreateInfoCount = 1; di.pQueueCreateInfos = &qi;
    VkDevice device; OK(vkCreateDevice(gpu, &di, nullptr, &device));
    VkQueue queue; vkGetDeviceQueue(device, 0, 0, &queue);
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(gpu, &mp);
    const auto allocate = [&](VkMemoryRequirements r, VkMemoryPropertyFlags want) {
        for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
            if ((r.memoryTypeBits >> i & 1) && (mp.memoryTypes[i].propertyFlags & want) == want)
            {
                VkMemoryAllocateInfo a{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, r.size, i };
                VkDeviceMemory m; OK(vkAllocateMemory(device, &a, nullptr, &m)); return m;
            }
        std::exit(1);
    };
    VkImageCreateInfo im{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    im.imageType = VK_IMAGE_TYPE_2D; im.format = VK_FORMAT_R8G8B8A8_UNORM; im.extent = { size.width, size.height, 1 };
    im.mipLevels = im.arrayLayers = 1; im.samples = VK_SAMPLE_COUNT_1_BIT;
    im.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkImage image; OK(vkCreateImage(device, &im, nullptr, &image));
    VkMemoryRequirements r; vkGetImageMemoryRequirements(device, image, &r);
    OK(vkBindImageMemory(device, image, allocate(r, 0), 0));
    VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = image; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = im.format; vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkImageView view; OK(vkCreateImageView(device, &vi, nullptr, &view));
    VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO }; bi.size = VkDeviceSize(size.width) * size.height * 4; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer buffer; OK(vkCreateBuffer(device, &bi, nullptr, &buffer));
    vkGetBufferMemoryRequirements(device, buffer, &r);
    VkDeviceMemory memory = allocate(r, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    OK(vkBindBufferMemory(device, buffer, memory, 0));
    VkCommandPoolCreateInfo pi{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO }; VkCommandPool pool; OK(vkCreateCommandPool(device, &pi, nullptr, &pool));
    VkCommandBufferAllocateInfo ai{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
    VkCommandBuffer c; OK(vkAllocateCommandBuffers(device, &ai, &c));
    VkCommandBufferBeginInfo b{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO }; vkBeginCommandBuffer(c, &b);
    VkImageMemoryBarrier t{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER }; t.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    t.newLayout = VK_IMAGE_LAYOUT_GENERAL; t.image = image; t.subresourceRange = vi.subresourceRange;
    t.srcQueueFamilyIndex = t.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &t);
    VkRenderingAttachmentInfo at{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO }; at.imageView = view; at.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    at.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; at.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri{ VK_STRUCTURE_TYPE_RENDERING_INFO }; ri.renderArea.extent = size; ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &at;
    vkCmdBeginRendering(c, &ri);
    picture::State s;
    s.lines = { { "GAME MEMORY 4 GB SPACE, 992 MB BACKED, 120 MS", 1 }, { "EVERY PAGE KEEPS WHAT IS WRITTEN", 1 }, { "TWO WINDOWS SHOW ONE BANK", 1 },
                { "NEW PAGES READ ZERO: 3 FAULTS, SIGNAL 11", 1 }, { "BACKING ON TOUCH: 30 US EACH", 1 }, { "WRITES SEEN: 256 OF 256, 60 US, SIGNAL 11", 1 },
                { "FAULTS NAME THE CODE THAT MADE THEM", 1 }, { "SMALL NUMBERS ARE KEPT, IN THREADS TOO", 1 }, { "LEFT: 10240 MB DIRECT, 400 MB FLEXIBLE", 1 },
                { "THE TITLE FOLDER TAKES FILES", 1 }, { "DISPLAY 3840X2160 AT 59.94 HZ", 1 }, { "SOUND OPEN: HOLD CROSS FOR A TONE", 1 },
                { "59.9 FRAMES A SECOND, LONGEST 17.1 MS, 0 LATE", 1 }, { "L2 AND R2 RUMBLE. HOLD OPTIONS TO END", 0 } };
    s.frame = 200; s.connected = true; s.buttons = 0x1001; s.left[0] = 1; s.left[1] = 1; s.right[0] = -0.5f; s.triggers[1] = 0.6f;
    picture::Draw(c, vkCmdClearAttachments, size, s);
    vkCmdEndRendering(c);
    VkBufferImageCopy copy{}; copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }; copy.imageExtent = im.extent;
    vkCmdCopyImageToBuffer(c, image, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &copy);
    OK(vkEndCommandBuffer(c));
    VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO }; si.commandBufferCount = 1; si.pCommandBuffers = &c;
    OK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE)); OK(vkQueueWaitIdle(queue));
    const uint8_t* p; OK(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, (void**)&p));
    std::FILE* out = std::fopen(argc > 1 ? argv[1] : "preview.ppm", "wb");
    std::fprintf(out, "P6\n%u %u\n255\n", size.width, size.height);
    for (size_t i = 0; i < size_t(size.width) * size.height; i++) std::fwrite(p + i * 4, 1, 3, out);
    std::fclose(out);
}
