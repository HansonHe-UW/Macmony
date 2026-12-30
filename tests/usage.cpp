#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include "usage.hpp"
#include <cassert>
#include <cstdio>

int main() {
    constexpr auto color = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
    constexpr auto depth = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    constexpr auto sampled = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    // RenderService used both textures as subpass inputs in descriptor writes.
    assert(hrAdapterUsage(0x17, sampled | color) == 0x97);
    assert(hrAdapterUsage(0x07, sampled | color) == 0x87);
    assert(hrAdapterUsage(0x07, sampled | depth) == 0x87);
    assert(hrAdapterUsage(0x97, sampled | color) == 0x97);
    assert(hrAdapterUsage(0x07, sampled) == 0x07);
    assert(hrAdapterUsage(0x07, 0) == 0x07);
    assert(hrAdapterUsage(0x13, color) == 0x13);
    puts("OK: image usage for both observed patterns, idempotence and unsupported formats");
}
