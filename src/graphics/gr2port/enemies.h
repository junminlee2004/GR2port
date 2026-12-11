// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/scene.h"

// opaque/G2_EN: the enemies' bodies and cores, drawn with the game's own programs.
namespace Gr2Port::Enemies {

/// Where the vertices of the lists the characters' depth takes keep their clip positions and find
/// the last frame's (Velocity::ClipHistory, and renderer.cpp's last clip modes), and with Motion
/// Warp the share of their motion they go on by.
struct Clips {
    u64 history;
    u64 last_history;
    u32 last_clip_mode;
    float share;
    /// Motion Warp's: the size of the frame's world, which Dynamic Resolution draws into the top
    /// left of the scene's images.
    std::array<float, 2> frame{};
};

/// After Textures::Start, SelfTranslucent::Start, Velocity::Start and FrameGeneration::Start:
/// starts building the pipelines on their own thread. The draws stay off until they are ready.
bool Start(const Device& device, vk::Format scene_format, vk::Format depth_format);

/// Render thread, after the device is lost and before Start runs again on a new one: keeps the
/// draws off until the new pipelines are built.
void DeviceGone();

/// Inside the characters' depth rendering: draws the enemies' depth from the packet at address,
/// which is at offset in buffer.
void RecordDepth(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, vk::Buffer buffer,
                 u64 offset, vk::Extent2D extent);
/// With Velocity::CharacterMotion, in place of RecordDepth, inside the rendering of the Character
/// list's motion over the characters' depth: draws the enemies' depth and their own motion.
void RecordMotion(vk::CommandBuffer cmd, const Scene::Header& header, u64 address,
                  vk::Buffer buffer, u64 offset, vk::Extent2D extent, const Clips& clips);
/// Between FrameGeneration::BeginCharacters and EndCharacters, at the picture's extent: draws the
/// enemies RecordMotion measured into Motion Warp's frame, at the places their vertices go on to.
void RecordWarp(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, vk::Buffer buffer,
                u64 offset, vk::Extent2D extent, const Clips& clips);

/// Whether the packet holds cores that SelfTranslucent::Record draws.
bool HasSelfTranslucent(const Scene::Header& header);

/// Inside SelfTranslucent's rendering, after the effects inside the skin: draws the cores into
/// its targets.
void RecordSelfTranslucent(vk::CommandBuffer cmd, const Scene::Header& header, u64 address,
                           vk::Buffer buffer, u64 offset, vk::Extent2D extent);

/// Inside the forward rendering into the scene's colour and depth, after SelfTranslucent::Record:
/// draws the enemies.
void RecordForward(vk::CommandBuffer cmd, const Scene::Header& header, u64 address,
                   vk::Buffer buffer, u64 offset, vk::Extent2D extent);

/// Inside the forward rendering, after the sky: draws the cores' alpha pass, G_BG_ENCore.
void RecordAlpha(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, vk::Buffer buffer,
                 u64 offset, vk::Extent2D extent);

} // namespace Gr2Port::Enemies
