// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"

namespace Gr2Port {
class Memory;
struct Image;
} // namespace Gr2Port

// MotionBlur: the game's blur along the screen's motion, after the bloom, with its own programs.
namespace Gr2Port::MotionBlur {

/// Creates the sets and the pipelines; scene_format is the scene's colour. With motion blur Low,
/// one reconstruction, its taps twice as far apart, over the tiles that move only, replaces the
/// two.
bool Start(const Device& device, Memory& memory, vk::Format scene_format);

/// Render thread, after the device is lost and before Start runs again on a new one: drops the
/// images unmade, as they vanish with the device.
void DeviceGone();

/// Render thread, between frames: whether the blur is motion blur Low's. With an upscaler on, it
/// always is.
void Choose(bool low);

/// Render thread: whether the frame's blur is motion blur Low's.
bool Low();

/// With the GPU idle: creates the images at extent. velocity is read in the general layout, the
/// scene's and the characters' depth in the depth read-only layout; scene is the colour it blurs.
bool Resize(vk::Extent2D extent, vk::ImageView velocity, vk::ImageView depth,
            vk::ImageView character_depth, vk::Image scene, vk::ImageView scene_view);

/// Outside rendering, after the bloom, with the scene's colour in the shader read layout: blurs it
/// with the constants of the packet at address, and leaves it in that layout. The frame draws at
/// extent, in the top left of the images (DynamicResolution).
void Record(vk::CommandBuffer cmd, u64 address, vk::Extent2D extent);

/// After Record: each tile's fastest motion of the tiles around it, in pixels of the frame's
/// render size with y down, in the general layout, for compute and pixel programs to sample.
vk::ImageView NeighborView();

/// After Resize: one of the two full-size images, whose memory holds images that passes of a frame
/// use before or after Record and that no later frame reads (Memory::CreateImageIn). Record waits
/// for the passes before it; each image's first use waits for BorrowerStages before it.
const Image& Lender(u32 index);

/// The stages of the passes that draw, clear, copy and read the images in the lenders' memory, and
/// those passes' writes.
inline constexpr vk::PipelineStageFlags2 BorrowerStages =
    vk::PipelineStageFlagBits2::eColorAttachmentOutput | vk::PipelineStageFlagBits2::eAllTransfer |
    vk::PipelineStageFlagBits2::eFragmentShader | vk::PipelineStageFlagBits2::eComputeShader;
inline constexpr vk::AccessFlags2 BorrowerWrites =
    vk::AccessFlagBits2::eColorAttachmentWrite | vk::AccessFlagBits2::eTransferWrite;

} // namespace Gr2Port::MotionBlur
