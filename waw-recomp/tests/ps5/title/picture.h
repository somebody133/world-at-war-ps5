#pragma once
// The test title's picture, all of it cleared rectangles: no shader, no texture,
// so what is wrong on screen is the display's doing and not the renderer's.
#include <string>
#include <vector>
#include <vulkan/vulkan.h>

namespace picture
{
    struct Line { std::string text; int state; };   // 0 plain, 1 passed, 2 failed

    struct State
    {
        std::vector<Line> lines;
        uint64_t frame = 0;
        // The controller: XINPUT_GAMEPAD's bits, sticks -1..1 with up positive.
        bool connected = false;
        uint16_t buttons = 0;
        float left[2] = {}, right[2] = {}, triggers[2] = {};
    };

    // Inside a rendering pass over the whole of `extent`.
    void Draw(VkCommandBuffer commands, PFN_vkCmdClearAttachments clear, VkExtent2D extent, const State& state);
}
