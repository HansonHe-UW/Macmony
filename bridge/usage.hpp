#pragma once
// HarmonyOS can read sampled textures as subpass inputs, including textures
// without COLOR_ATTACHMENT usage. Lavapipe builds the required shader image
// resources at image creation time. Do not promote unsupported formats.
static inline VkImageUsageFlags hrAdapterUsage(VkImageUsageFlags usage, VkFormatFeatureFlags support) {
    constexpr VkFormatFeatureFlags attachments=VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
                                                VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (usage & VK_IMAGE_USAGE_SAMPLED_BIT && support & attachments)
        return usage | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    return usage;
}
