// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"

// <vulkan/vulkan.h> must first be included through vk_common.h, which configures it.
#include <ffx_vk_portable.h>

namespace Gr2Port {

/// An image as the FidelityFX portable interface takes it: one mip level, one layer.
inline FfxVkPortableImage PortableImage(vk::Image image, vk::Format format, vk::Extent2D extent,
                                        vk::ImageUsageFlags usage, vk::ImageAspectFlags aspect,
                                        FfxVkPortableResourceState state) {
    return {
        .structSize = sizeof(FfxVkPortableImage),
        .image = static_cast<VkImage>(image),
        .format = static_cast<VkFormat>(format),
        .extent = {extent.width, extent.height},
        .mipCount = 1,
        .arrayLayers = 1,
        .usage = static_cast<VkImageUsageFlags>(usage),
        .aspect = static_cast<VkImageAspectFlags>(aspect),
        .state = state,
    };
}

} // namespace Gr2Port
