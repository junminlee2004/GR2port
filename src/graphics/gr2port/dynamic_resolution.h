// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"
#include "graphics/gr2port/settings.h"
#include "graphics/renderer_vulkan/vk_common.h"

// The Dynamic Resolution setting: the scene's images keep their full size, and each frame draws
// the scene into their top left corner at a scale of that size, from a third to all of it, which
// falls while the scene's GPU time is over the target frame rate's and rises again while it is
// well under. The game thread writes each frame's scale into its packet as it captures the frame,
// and the render thread draws the frame at that scale and measures it.
namespace Gr2Port::DynamicResolution {

/// Render thread, before the first frame: runs at target, or not at all when it is Off; least is
/// the smallest scale the upscaler takes, at least Settings::DynamicResolutionLeast.
void Start(Settings::DynamicResolution target, float least);

/// Render thread: while it runs, runs at target instead, if target is not Off.
void Retarget(Settings::DynamicResolution target);

/// Whether the scale follows the GPU time.
bool On();

/// Game thread: the scale of the frame being captured; 1 while off.
float Scale();

/// Render thread: the GPU time of the scene of a frame drawn at scale, from its first pass to its
/// picture, in milliseconds.
void Measure(float scene_ms, float scale);

/// Any thread: the size a frame at scale draws the scene at, for the scene's full size. full itself
/// at a scale of 1.
vk::Extent2D FrameExtent(vk::Extent2D full, float scale);

} // namespace Gr2Port::DynamicResolution
