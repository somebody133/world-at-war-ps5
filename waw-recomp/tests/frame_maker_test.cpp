// Frame generation (gpu/vulkan/frame_maker.h) on whichever Vulkan device is
// here: a square that moves is made halfway between its two places, nothing is
// made across a cut, a gauge the title laid over it stays whole, and the
// validation layer, where there is one, has nothing
// to say. And when made frames are left out (ps5/frame_gen.h). Lossless
// Scaling's part runs only when asked for ("dll", with a Lossless.dll in its
// place, or "stub" with one of stand-in shaders).
#include "runtime/gpu/vulkan/frame_maker.h"
#include "runtime/gpu/vulkan/sharpen.h"
#include "runtime/gpu/vulkan/util.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

// sharpen.cpp's, which has nothing to forget here.
void vk::sharpen::ForgetFrames() {}

namespace
{
    int g_complaints = 0;
    VKAPI_ATTR VkBool32 VKAPI_CALL Complain(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT,
                                            const VkDebugUtilsMessengerCallbackDataEXT* data, void*)
    {
        if (g_complaints++ < 10) std::fprintf(stderr, "validation: %s\n", data->pMessage);
        return VK_FALSE;
    }

    void TestPace()
    {
        using ps5::frame_gen::Pace;
        const auto run = [](Pace& pace, double ms, double seconds) {
            int made = 0, frames = 0;
            for (double at = 0; at < seconds * 1000; at += ms, frames++) made += pace.Frame(ms);
            return double(made) / frames;
        };
        Pace pace;
        assert(run(pace, 16.68, 60) == 1);          // it keeps up
        assert(run(pace, 18.5, 1.5) == 1);          // a second under is let go
        assert(run(pace, 16.68, 5) == 1);
        run(pace, 20, 2.1);                          // two are not
        assert(run(pace, 16.68, 9) == 0);
        run(pace, 16.68, 1.5);
        assert(run(pace, 16.68, 3) == 1);
        run(pace, 20, 2.1);                          // again, and soon: twice as long
        assert(run(pace, 16.68, 19) == 0);
        run(pace, 16.68, 1.5);
        assert(run(pace, 16.68, 40) == 1);
        assert(pace.Frame(5000));                    // a load is no sign of a slow title
        assert(pace.Frame(16.68));
    }

    double g_ms = 0;
    int g_timed = 0;
}

int main(int argc, char** argv)
{
    TestPace();

    uint32_t layers = 0;
    vkEnumerateInstanceLayerProperties(&layers, nullptr);
    std::vector<VkLayerProperties> known(layers);
    vkEnumerateInstanceLayerProperties(&layers, known.data());
    const char* const layer = "VK_LAYER_KHRONOS_validation";
    const char* const debug = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    bool checked = false;
    for (const auto& one : known) checked = checked || !std::strcmp(one.layerName, layer);

    VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo make{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    make.pApplicationInfo = &app;
    const VkValidationFeatureEnableEXT sync = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT more{ VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT };
    more.enabledValidationFeatureCount = 1;
    more.pEnabledValidationFeatures = &sync;
    if (checked)
    {
        make.pNext = &more;
        make.enabledLayerCount = make.enabledExtensionCount = 1;
        make.ppEnabledLayerNames = &layer;
        make.ppEnabledExtensionNames = &debug;
    }
    VkInstance instance;
    uint32_t count = 1;
    VkPhysicalDevice physical;
    if (vkCreateInstance(&make, nullptr, &instance) != VK_SUCCESS || vkEnumeratePhysicalDevices(instance, &count, &physical) < 0 || !count)
    {
        std::puts("frame_maker_test: no Vulkan device here");
        return 0;
    }
    if (checked)
    {
        VkDebugUtilsMessengerCreateInfoEXT listen{ VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
        listen.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
        listen.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
        listen.pfnUserCallback = Complain;
        VkDebugUtilsMessengerEXT messenger;
        reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"))(
            instance, &listen, nullptr, &messenger);
    }
    const float one = 1;
    VkDeviceQueueCreateInfo queues{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    queues.queueCount = 1;
    queues.pQueuePriorities = &one;
    VkPhysicalDeviceFeatures has{}, wants{};
    vkGetPhysicalDeviceFeatures(physical, &has);
    wants.shaderStorageImageExtendedFormats = has.shaderStorageImageExtendedFormats;
    wants.shaderStorageImageReadWithoutFormat = has.shaderStorageImageReadWithoutFormat;
    wants.shaderStorageImageWriteWithoutFormat = has.shaderStorageImageWriteWithoutFormat;
    wants.shaderInt16 = has.shaderInt16;
    VkDeviceCreateInfo with{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    with.pNext = vk::frame_maker::Features(physical, nullptr);
    with.queueCreateInfoCount = 1;
    with.pQueueCreateInfos = &queues;
    with.pEnabledFeatures = &wants;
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
    constexpr uint32_t kWidth = 640, kHeight = 360;
    VkBufferCreateInfo buffer{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    buffer.size = 2 * kWidth * kHeight * 4;
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer staging, back;
    uint8_t *bytes, *seen;
    VkMemoryRequirements needs;
    for (const auto& [handle, mapped] : { std::pair{ &staging, &bytes }, std::pair{ &back, &seen } })
    {
        vkCreateBuffer(device, &buffer, nullptr, handle);
        vkGetBufferMemoryRequirements(device, *handle, &needs);
        const VkDeviceMemory held = allocate(needs, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        vkBindBufferMemory(device, *handle, held, 0);
        vkMapMemory(device, held, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(mapped));
    }

    VkImageCreateInfo image{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = VK_FORMAT_R8G8B8A8_UNORM;
    image.extent = { kWidth, kHeight, 1 };
    image.mipLevels = image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImage title, before;               // the frame, and the same before its 2D
    for (VkImage* one : { &title, &before })
    {
        vkCreateImage(device, &image, nullptr, one);
        vkGetImageMemoryRequirements(device, *one, &needs);
        vkBindImageMemory(device, *one, allocate(needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0);
    }

    VkCommandPoolCreateInfo pool{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool commands;
    vkCreateCommandPool(device, &pool, nullptr, &commands);
    VkCommandBufferAllocateInfo take{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    take.commandPool = commands;
    take.commandBufferCount = 1;
    VkCommandBuffer cmd;
    vkAllocateCommandBuffers(device, &take, &cmd);

    // A pattern that moves over a still ground: both have detail.
    const auto picture = [&](int left, bool other) {
        for (int y = 0; y < int(kHeight); y++)
            for (int x = 0; x < int(kWidth); x++)
            {
                uint8_t* p = bytes + (y * kWidth + x) * 4;
                const bool inside = x >= left && x < left + 160 && y >= 100 && y < 260;
                const int u = x - left, v = y - 100;
                // Cells of a brightness that never repeats in a row.
                const auto cell = [](unsigned a, unsigned b) { return ((a * 2654435761u ^ b * 2246822519u) >> 13) % 160; };
                const int light = other ? 230 : inside ? 60 + int(cell(u / 12, v / 12)) : 20 + int(cell(x / 20 + 99, y / 20)) / 4;
                p[0] = p[1] = uint8_t(light);
                p[2] = uint8_t(light / 2);
                p[3] = 255;
            }
    };
    // What the title lays over it: bars of a gauge in the square's way, and a
    // faint shade over the rest.
    const auto gauge = [](int x, int y) { return x >= 200 && x < 360 && y >= 150 && y < 200 && (x / 10) % 2; };
    const auto lay = [&] {
        uint8_t* const whole = bytes + kWidth * kHeight * 4;
        for (int i = 0; i < int(kWidth * kHeight); i++)
            for (int c = 0; c < 4; c++)
                whole[i * 4 + c] = c == 3 ? 255 : gauge(i % kWidth, i / kWidth) ? 250 : uint8_t(bytes[i * 4 + c] + 4);
    };
    int frame = 0;
    const auto give = [&](ps5::frame_gen::Maker maker, bool follows, bool wantMade, uint32_t lines = 0, bool laid = false) {
        vkResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        vkBeginCommandBuffer(cmd, &begin);
        VkBufferImageCopy copy{};
        copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        copy.imageExtent = { kWidth, kHeight, 1 };
        for (const VkImage to : { title, before })
        {
            copy.bufferOffset = laid && to == title ? kWidth * kHeight * 4 : 0;
            vk::util::Barrier(cmd, to, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                              VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            vkCmdCopyBufferToImage(cmd, staging, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            vk::util::Barrier(cmd, to, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                              VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        }
        copy.bufferOffset = 0;
        const vk::frame_maker::Draw draw{ physical, device, cmd, uint32_t(frame++ % 2), title, laid ? before : VK_NULL_HANDLE,
                                          kWidth, kHeight, lines, follows };
        vk::frame_maker::Frames out;
        assert(vk::frame_maker::Record(maker, draw, out));
        assert(out.real && bool(out.made) == wantMade);
        assert(out.height == (lines ? lines : kHeight));
        copy.imageExtent = { out.width, out.height, 1 };
        vkCmdCopyImageToBuffer(cmd, out.made ? out.made : out.real, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, back, 1, &copy);
        VkMemoryBarrier seenByHost{ VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT };
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &seenByHost, 0, nullptr, 0, nullptr);
        vkEndCommandBuffer(cmd);
        VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        assert(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE) == VK_SUCCESS && vkQueueWaitIdle(queue) == VK_SUCCESS);
    };
    // How far what came back is from the picture with the square at `left`, on average.
    const auto off = [&](int left) {
        std::vector<uint8_t> kept(seen, seen + kWidth * kHeight * 4);
        picture(left, false);
        double sum = 0;
        for (size_t i = 0; i < kept.size(); i += 4) sum += std::abs(int(kept[i]) - int(bytes[i]));
        return sum / (kWidth * kHeight);
    };
    vk::frame_maker::OnTime([](double ms) { g_ms += ms; g_timed++; });

    using ps5::frame_gen::Maker;
    for (const Maker maker : { Maker::Amd, Maker::Lossless })
    {
        // With "stub", the DLL there has stand-in shaders, which mix the two
        // frames: only that all of it runs is looked at.
        const bool stub = argc > 1 && !std::strcmp(argv[1], "stub");
        if (maker == Maker::Lossless && argc < 2) continue;
        const int first = maker == Maker::Amd ? 1 : 2;   // how many frames it needs before one can be made
        int left = 100;
        for (int i = 0; i < 8; i++, left += 16)
        {
            picture(left, false);
            give(maker, i > 0, i >= first);
        }
        left -= 16;
        const double half = off(left - 8), now = off(left), then = off(left - 16);
        std::fprintf(stderr, "%s: %.2f from the frame between, %.2f from this one, %.2f from the last; %.1f ms each\n",
                    ps5::frame_gen::Name(maker), half, now, then, g_timed ? g_ms / g_timed : 0);
        if (!(maker == Maker::Lossless && stub)) assert(half < 0.35 * now && half < 0.35 * then);
        assert(g_timed > 0);
        // The same with a gauge over it. It comes back as it is, and beside
        // it the square is halfway with the shade over it.
        for (const bool laid : { false, true })
        {
            left = 100;
            for (int i = 0; i < 8; i++, left += 16)
            {
                picture(left, false);
                if (!laid) std::memcpy(bytes + kWidth * kHeight * 4, bytes, kWidth * kHeight * 4);
                lay();
                if (!laid) std::memcpy(bytes, bytes + kWidth * kHeight * 4, kWidth * kHeight * 4);
                give(maker, i > 0, i >= first, 0, laid);
            }
            left -= 16;
            picture(left - 8, false);
            double worst = 0, sum = 0;
            for (int i = 0; i < int(kWidth * kHeight); i++)
            {
                const int x = i % kWidth, y = i / kWidth;
                const bool near = x >= 196 && x < 364 && y >= 146 && y < 204;
                if (gauge(x, y)) worst = std::max(worst, std::abs(seen[i * 4] - 250.0));
                else if (!near) sum += std::abs(seen[i * 4] - (bytes[i * 4] + 4.0));
            }
            sum /= kWidth * kHeight;
            std::fprintf(stderr, "%s, a gauge %s: at worst %.0f off in it, %.2f beside it\n", ps5::frame_gen::Name(maker),
                        laid ? "laid over" : "in the picture", worst, sum);
            if (laid) assert(worst == 0 && (stub || sum < 0.35 * now));
        }
        // A cut the presenter knows of.
        picture(300, true);
        give(maker, false, false);
        if (maker == Maker::Lossless) give(maker, true, false);
        give(maker, true, true);
        // Shown with fewer lines: another size, from the start.
        give(maker, true, false, 180);
        g_ms = g_timed = 0;
    }
    vkDeviceWaitIdle(device);
    vk::frame_maker::Destroy();
    assert(!g_complaints);
    std::printf("frame_maker_test: ok%s\n", checked ? ", validated" : "");
}
