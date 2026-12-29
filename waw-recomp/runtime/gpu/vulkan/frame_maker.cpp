// The frame between two of the title's (frame_maker.h).
#include "frame_maker.h"

#if defined(MW2_PS5) && defined(MW2_HAVE_VULKAN)
#include "sharpen.h"
#include "util.h"
#include "shaders/hold_shaders.inc"
#include "../../log.h"
#include "../../../third_party/framegen/amd/ps5_framegen.h"
#include "../../../third_party/framegen/lossless/lsfg_backend.h"

#include <chrono>
#include <memory>
#include <utility>
#include <vector>

namespace
{
    using ps5::frame_gen::Maker;
    using ps5::frame_gen::State;

    struct
    {
        VkDevice device = VK_NULL_HANDLE;
        Maker maker = Maker::Off;
        uint32_t width = 0, height = 0;
        bool failed = false;
        std::unique_ptr<ps5::framegen::interpolator> amd;
        std::unique_ptr<lsfg::Backend> lossless;
        bool half = false;                       // what Lossless Scaling's shaders need, on this device
        lsfg::ShaderModules shaders;
        // What the presenter was last given, laid out for its copies; the
        // makers want them as they had them.
        VkImage lent[2]{};
        // Laying the title's 2D over a made frame (shaders/hold.comp): the
        // finished frame at the made one's size, and the pass.
        struct
        {
            VkImage whole = VK_NULL_HANDLE;
            VkDeviceMemory memory = VK_NULL_HANDLE;
            VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
            VkPipelineLayout layout = VK_NULL_HANDLE;
            VkPipeline pipeline = VK_NULL_HANDLE;
            VkDescriptorPool pool = VK_NULL_HANDLE;
            VkDescriptorSet sets[vk::frame_maker::kSlots]{};
            std::vector<std::pair<VkImage, VkImageView>> views;
            bool tried = false;
        } hold;
        // Two stamps a slot around the maker's work.
        VkQueryPool stamps = VK_NULL_HANDLE;
        double tickMs = 0;
        bool stamped[vk::frame_maker::kSlots]{};
        void (*told)(double) = nullptr;
    } g;

    // The search for motion is made on a smaller picture above 1440 lines,
    // where it costs the most and a pixel is the smallest.
    constexpr uint64_t kLarge = 2560ull * 1440;

    State LoadLossless()
    {
        const std::string path = lsfg::FindLosslessDll(ps5::frame_gen::kLosslessFolder);
        lsfg::u64 bytes = 0;
        bool translated = false;
        const lsfg::LosslessStatus status = lsfg::LoadShaderModules(path, g.shaders, &bytes, &translated);
        if (status == lsfg::LosslessStatus::Ok)
        {
            LOGI("frame generation: Lossless.dll, %llu bytes: LSFG 3.1%s", (unsigned long long)bytes,
                 translated ? ", translated from its Direct3D bytecode" : "");
            return State::Starting;
        }
        LOGW("frame generation: Lossless.dll, %llu bytes: %s", (unsigned long long)bytes, lsfg::LosslessStatusText(status));
        return status == lsfg::LosslessStatus::NotInstalled ? State::NoDll : State::BadDll;
    }

    bool Make(Maker maker, const vk::frame_maker::Draw& draw, uint32_t width, uint32_t height)
    {
        const auto began = std::chrono::steady_clock::now();
        g.device = draw.device;
        g.maker = maker;
        g.width = width;
        g.height = height;
        const bool large = uint64_t(width) * height > kLarge;
        std::string error;
        if (maker == Maker::Amd)
        {
            g.amd = std::make_unique<ps5::framegen::interpolator>();
            if (g.amd->create(draw.physical, draw.device, width, height, error, vk::sharpen::kFrameFormat))
                g.amd->set_half_res_flow(large);
        }
        else
        {
            if (!g.half) error = "the driver lacks half floats or storage images without a format";
            else if (g.shaders.empty())
                if (const State state = LoadLossless(); state != State::Starting)
                {
                    ps5::frame_gen::Set(state);
                    return false;
                }
            if (error.empty())
            {
                g.lossless = std::make_unique<lsfg::Backend>();
                g.lossless->Create(draw.physical, draw.device, g.shaders, width, height, vk::sharpen::kFrameFormat,
                                   large ? 0.5f : 1.0f, error);
            }
        }
        if (!error.empty())
        {
            LOGW("frame generation: %s cannot run: %s", ps5::frame_gen::Name(maker), error.c_str());
            ps5::frame_gen::Set(State::Failed);
            return false;
        }

        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(draw.physical, &properties);
        VkQueryPoolCreateInfo queries{ VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
        queries.queryType = VK_QUERY_TYPE_TIMESTAMP;
        queries.queryCount = 2 * vk::frame_maker::kSlots;
        g.tickMs = properties.limits.timestampPeriod / 1e6;
        if (!properties.limits.timestampComputeAndGraphics ||
            vkCreateQueryPool(draw.device, &queries, nullptr, &g.stamps) != VK_SUCCESS)
            g.stamps = VK_NULL_HANDLE;
        LOGI("frame generation: %s at %ux%u%s, made ready in %lld ms", ps5::frame_gen::Name(maker), width, height,
             large ? ", motion looked for at half size" : "",
             (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count());
        return true;
    }

    bool MakeHold(const vk::frame_maker::Draw& draw)
    {
        auto& h = g.hold;
        if (h.tried) return h.pipeline != VK_NULL_HANDLE;
        h.tried = true;
        VkImageCreateInfo image{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        image.imageType = VK_IMAGE_TYPE_2D;
        image.format = vk::sharpen::kFrameFormat;
        image.extent = { g.width, g.height, 1 };
        image.mipLevels = image.arrayLayers = 1;
        image.samples = VK_SAMPLE_COUNT_1_BIT;
        image.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (vkCreateImage(g.device, &image, nullptr, &h.whole) != VK_SUCCESS) return false;
        VkMemoryRequirements needs{};
        vkGetImageMemoryRequirements(g.device, h.whole, &needs);
        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(draw.physical, &memory);
        VkMemoryAllocateInfo allocate{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        allocate.allocationSize = needs.size;
        allocate.memoryTypeIndex = vk::util::FindMemory(memory, needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (allocate.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(g.device, &allocate, nullptr, &h.memory) != VK_SUCCESS ||
            vkBindImageMemory(g.device, h.whole, h.memory, 0) != VK_SUCCESS)
            return false;

        VkDescriptorSetLayoutBinding bindings[3]{};
        for (uint32_t i = 0; i < 3; i++)
            bindings[i] = { i, i ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1,
                            VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo set{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        set.bindingCount = 3;
        set.pBindings = bindings;
        if (vkCreateDescriptorSetLayout(g.device, &set, nullptr, &h.setLayout) != VK_SUCCESS) return false;
        VkPipelineLayoutCreateInfo layout{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        layout.setLayoutCount = 1;
        layout.pSetLayouts = &h.setLayout;
        if (vkCreatePipelineLayout(g.device, &layout, nullptr, &h.layout) != VK_SUCCESS) return false;
        const VkDescriptorPoolSize sizes[2]{ { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, vk::frame_maker::kSlots },
                                             { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2 * vk::frame_maker::kSlots } };
        VkDescriptorPoolCreateInfo pool{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        pool.maxSets = vk::frame_maker::kSlots;
        pool.poolSizeCount = 2;
        pool.pPoolSizes = sizes;
        if (vkCreateDescriptorPool(g.device, &pool, nullptr, &h.pool) != VK_SUCCESS) return false;
        for (VkDescriptorSet& one : h.sets)
        {
            VkDescriptorSetAllocateInfo take{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
            take.descriptorPool = h.pool;
            take.descriptorSetCount = 1;
            take.pSetLayouts = &h.setLayout;
            if (vkAllocateDescriptorSets(g.device, &take, &one) != VK_SUCCESS) return false;
        }
        VkShaderModuleCreateInfo code{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        code.codeSize = sizeof kHoldCompute;
        code.pCode = kHoldCompute;
        VkShaderModule module = VK_NULL_HANDLE;
        if (vkCreateShaderModule(g.device, &code, nullptr, &module) != VK_SUCCESS) return false;
        VkComputePipelineCreateInfo pipeline{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        pipeline.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipeline.stage.module = module;
        pipeline.stage.pName = "main";
        pipeline.layout = h.layout;
        if (vkCreateComputePipelines(g.device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &h.pipeline) != VK_SUCCESS)
            h.pipeline = VK_NULL_HANDLE;
        vkDestroyShaderModule(g.device, module, nullptr);
        return h.pipeline != VK_NULL_HANDLE;
    }

    VkImageView HoldView(VkImage image)
    {
        for (const auto& [of, view] : g.hold.views)
            if (of == image) return view;
        VkImageViewCreateInfo info{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        info.image = image;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = VK_FORMAT_R8G8B8A8_UNORM;
        info.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        VkImageView view = VK_NULL_HANDLE;
        if (vkCreateImageView(g.device, &info, nullptr, &view) != VK_SUCCESS) return VK_NULL_HANDLE;
        g.hold.views.push_back({ image, view });
        return view;
    }

    // The 2D over `made`, which was made from `bare`; all three in GENERAL.
    // False where it cannot be.
    bool Hold(const vk::frame_maker::Draw& draw, VkImage made, VkImage bare)
    {
        auto& h = g.hold;
        VkDescriptorImageInfo images[3]{ { VK_NULL_HANDLE, HoldView(made), VK_IMAGE_LAYOUT_GENERAL },
                                         { VK_NULL_HANDLE, HoldView(bare), VK_IMAGE_LAYOUT_GENERAL },
                                         { VK_NULL_HANDLE, HoldView(h.whole), VK_IMAGE_LAYOUT_GENERAL } };
        VkWriteDescriptorSet writes[3]{};
        for (uint32_t i = 0; i < 3; i++)
        {
            if (!images[i].imageView) return false;
            writes[i] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            writes[i].dstSet = h.sets[draw.slot];
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = i ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            writes[i].pImageInfo = &images[i];
        }
        vkUpdateDescriptorSets(g.device, 3, writes, 0, nullptr);
        vk::util::Barrier(draw.commands, made, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                          VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        vkCmdBindPipeline(draw.commands, VK_PIPELINE_BIND_POINT_COMPUTE, h.pipeline);
        vkCmdBindDescriptorSets(draw.commands, VK_PIPELINE_BIND_POINT_COMPUTE, h.layout, 0, 1, &h.sets[draw.slot], 0, nullptr);
        vkCmdDispatch(draw.commands, (g.width + 7) / 8, (g.height + 7) / 8, 1);
        return true;
    }

    void FreeHold()
    {
        auto& h = g.hold;
        for (const auto& [image, view] : h.views) vkDestroyImageView(g.device, view, nullptr);
        if (h.pipeline) vkDestroyPipeline(g.device, h.pipeline, nullptr);
        if (h.layout) vkDestroyPipelineLayout(g.device, h.layout, nullptr);
        if (h.pool) vkDestroyDescriptorPool(g.device, h.pool, nullptr);
        if (h.setLayout) vkDestroyDescriptorSetLayout(g.device, h.setLayout, nullptr);
        if (h.whole) vkDestroyImage(g.device, h.whole, nullptr);
        if (h.memory) vkFreeMemory(g.device, h.memory, nullptr);
        h = {};
    }

    void Free()
    {
        vk::sharpen::ForgetFrames();
        FreeHold();
        g.amd.reset();
        g.lossless.reset();
        if (g.stamps) vkDestroyQueryPool(g.device, g.stamps, nullptr);
        g.stamps = VK_NULL_HANDLE;
        for (bool& stamped : g.stamped) stamped = false;
        g.lent[0] = g.lent[1] = VK_NULL_HANDLE;
        g.maker = Maker::Off;
    }

    void ReadStamps(uint32_t slot)
    {
        if (!g.stamped[slot]) return;
        g.stamped[slot] = false;
        uint64_t at[2]{};
        if (vkGetQueryPoolResults(g.device, g.stamps, 2 * slot, 2, sizeof at, at, sizeof at[0], VK_QUERY_RESULT_64_BIT) == VK_SUCCESS &&
            at[1] > at[0] && g.told)
            if (const double ms = double(at[1] - at[0]) * g.tickMs; ms < 1000) g.told(ms);
    }
}

bool vk::frame_maker::Record(Maker maker, const Draw& draw, Frames& out)
{
    if (g.failed || maker == Maker::Off || !draw.width || !draw.height) return false;
    const bool shrinks = draw.lines && draw.lines < draw.height;
    const uint32_t height = shrinks ? draw.lines : draw.height;
    const uint32_t width = shrinks ? uint32_t(uint64_t(draw.width) * height / draw.height) : draw.width;
    bool follows = draw.follows;
    if (maker != g.maker || width != g.width || height != g.height)
    {
        // The title keeps its size; another is made once.
        if (g.maker != Maker::Off) { vkDeviceWaitIdle(draw.device); Free(); }
        if (!Make(maker, draw, width, height))
        {
            Free();
            g.failed = true;
            return false;
        }
        follows = false;
    }
    if (g.stamps) ReadStamps(draw.slot);

    // The last frame's work was another submission, and what the makers keep
    // from it is read by this one.
    VkMemoryBarrier kept{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    kept.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    kept.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    constexpr VkPipelineStageFlags kBoth = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    vkCmdPipelineBarrier(draw.commands, kBoth, kBoth, 0, 1, &kept, 0, nullptr, 0, nullptr);
    for (VkImage& lent : g.lent)
        if (const VkImage image = std::exchange(lent, VK_NULL_HANDLE))
            util::Barrier(draw.commands, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                          0, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    const bool holds = draw.bare && MakeHold(draw);
    // The title's frame into the maker's own copy of it.
    VkImage real = VK_NULL_HANDLE;
    if (g.amd)
    {
        g.amd->prepare(draw.commands);
        real = g.amd->frame_image();
    }
    else
    {
        if (!follows) g.lossless->Reset();
        real = g.lossless->FrameImage();
    }
    VkImageBlit blit{};
    blit.srcSubresource = blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    blit.srcOffsets[1] = { int32_t(draw.width), int32_t(draw.height), 1 };
    blit.dstOffsets[1] = { int32_t(width), int32_t(height), 1 };
    const auto copy = [&](VkImage from, VkImage to) {
        util::Barrier(draw.commands, to, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdBlitImage(draw.commands, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                       &blit, shrinks ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
        util::Barrier(draw.commands, to, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                      VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    };
    copy(holds ? draw.bare : draw.frame, real);
    if (holds) copy(draw.frame, g.hold.whole);

    if (g.stamps)
    {
        vkCmdResetQueryPool(draw.commands, g.stamps, 2 * draw.slot, 2);
        vkCmdWriteTimestamp(draw.commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.stamps, 2 * draw.slot);
    }
    bool made = g.amd ? g.amd->record(draw.commands, !follows) : g.lossless->Record(draw.commands);
    const VkImage output = g.amd ? g.amd->output_image() : g.lossless->OutputImage();
    if (made && holds) made = Hold(draw, output, real);
    if (g.stamps)
    {
        vkCmdWriteTimestamp(draw.commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.stamps, 2 * draw.slot + 1);
        g.stamped[draw.slot] = made;
    }
    if (g.amd) g.amd->advance();

    const auto toCopy = [&](VkImage image) {
        util::Barrier(draw.commands, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT);
    };
    out = { holds ? g.hold.whole : real, made ? output : VK_NULL_HANDLE, width, height };
    // The makers want theirs back as they had it; `whole` is written anew.
    toCopy(out.real);
    if (!holds) g.lent[0] = real;
    if (made) toCopy(g.lent[1] = output);
    return true;
}

void vk::frame_maker::OnTime(void (*told)(double ms)) { g.told = told; }

void* vk::frame_maker::Features(VkPhysicalDevice physical, void* next)
{
    static VkPhysicalDeviceShaderFloat16Int8Features half{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES };
    static VkPhysicalDeviceVulkanMemoryModelFeatures model{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES };
    half.pNext = &model;
    model.pNext = nullptr;
    VkPhysicalDeviceFeatures2 query{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    query.pNext = &half;
    vkGetPhysicalDeviceFeatures2(physical, &query);
    g.half = half.shaderFloat16 && query.features.shaderStorageImageWriteWithoutFormat;
    model.pNext = next;
    return &half;
}

void vk::frame_maker::Destroy()
{
    if (g.maker != Maker::Off) Free();
    g.shaders.clear();
    g.failed = false;
}
#endif
