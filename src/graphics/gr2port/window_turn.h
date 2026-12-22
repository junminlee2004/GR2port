// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"
#include "graphics/renderer_vulkan/vk_common.h"

namespace Gr2Port {

/// How a window's images are turned from the picture they show, a quarter of a turn at most: on a
/// phone whose landscape window sits on a portrait panel, the images lie as the panel does.
enum class Turn : u32 {
    None,
    Clockwise,
    Counterclockwise,
};

/// The turn that spares the display the turning of a surface's images.
inline Turn TurnOf(const vk::SurfaceCapabilitiesKHR& caps) {
    using Transform = vk::SurfaceTransformFlagBitsKHR;
    if (!(caps.supportedTransforms & caps.currentTransform)) {
        return Turn::None;
    }
    return caps.currentTransform == Transform::eRotate90    ? Turn::Clockwise
           : caps.currentTransform == Transform::eRotate270 ? Turn::Counterclockwise
                                                            : Turn::None;
}

/// The size of the turned image of a picture of extent.
inline vk::Extent2D Turned(Turn turn, vk::Extent2D extent) {
    return turn == Turn::None ? extent : vk::Extent2D{extent.height, extent.width};
}

/// Where the area of a picture of extent lies in its turned image.
inline vk::Rect2D Turned(Turn turn, vk::Extent2D extent, vk::Rect2D area) {
    const s32 right = static_cast<s32>(extent.width - area.extent.width) - area.offset.x;
    const s32 below = static_cast<s32>(extent.height - area.extent.height) - area.offset.y;
    switch (turn) {
    case Turn::Clockwise:
        return {{below, area.offset.x}, Turned(turn, area.extent)};
    case Turn::Counterclockwise:
        return {{area.offset.y, right}, Turned(turn, area.extent)};
    default:
        return area;
    }
}

} // namespace Gr2Port
