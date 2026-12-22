// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"

namespace Gr2Port {
class Memory;
}

// The game's Velocity step, on the render thread: how far each pixel moved on the screen since the
// last frame, in clip space.
namespace Gr2Port::Velocity {

/// Creates the pipeline.
bool Start(const Device& device, Memory& memory);

/// Render thread, after the device is lost and before Start runs again on a new one: drops the
/// images and the clip histories unmade, as they vanish with the device, and gives the history its
/// first room again.
void DeviceGone();

/// With the GPU idle: creates the image at extent, to fill from the scene's and the characters'
/// depth.
bool Resize(vk::Extent2D extent, vk::ImageView depth, vk::ImageView character_depth);

/// Outside rendering: a drawn frame, with both depths readable, gets its motion at its extent in
/// the image's top left (DynamicResolution), any other frame holds still. Compute shaders can then
/// read the image in the general layout. If levels is not null, a drawn frame's program also
/// writes the occlusion's depth levels into it (World::BeginDepthLevels). If viewed is false,
/// nothing reads View this frame, and Record may leave the image be.
void Record(vk::CommandBuffer cmd, bool drawn, u64 packet_address, vk::Extent2D extent,
            vk::DescriptorSet levels, bool viewed);
/// With CharacterMotion, after Record for a drawn frame whose last frame was drawn just before it:
/// writes the motion of the packet's Moving list (Scene::DrawList::Moving), that of scene ring
/// slot slot, into MotionImage where the scene shows its draws. MotionImage stays in the general
/// layout.
void RecordMovingDraws(vk::CommandBuffer cmd, const Scene::Header& header, u64 packet_address,
                       u32 slot, vk::Extent2D extent);

vk::ImageView View();

/// The upscaler's and frame generation's motion, R16G16 like View's but with characters moving
/// with the camera where CharacterMotion does not measure them, in the general layout after Record.
/// With Motion Warp and no upscaler, on a GPU whose pixel shaders may write storage images, Record
/// leaves the image be: MotionFilled is false, and the image holds the Moving list's motion alone,
/// at the pixels MotionMarksView marks.
vk::Image MotionImage();
vk::ImageView MotionView();
bool MotionFilled();
/// With MotionMarked, which Motion Warp has on a GPU whose pixel shaders may write storage images
/// or without CharacterMotion: the marks of where a drawn frame's motion is not the camera's at
/// the scene's depth, a texel for each MotionMarkPixels by MotionMarkPixels of the scene's pixels
/// with a bit a pixel (scene.glsl's MotionMarkBit), where a character stood in front of the
/// scene's depth at Record, whose motion CharacterMotionImage or the camera at the characters'
/// depth gives, and 16 bits higher where RecordMovingDraws drew, whose motion MotionImage holds.
/// R32Uint, in the general layout after Record for the compute shader to sample.
inline constexpr u32 MotionMarkPixels = 4;
bool MotionMarked();
vk::ImageView MotionMarksView();

/// With an upscaler or frame generation, on a GPU whose vertex shaders may write storage buffers,
/// the characters' depth pass measures the Character list's own motion for MotionImage.
bool CharacterMotion();
/// The image of that motion, in CharacterMotionFormat at the scene's size, which the pass clears to
/// zeros and leaves in the shader read-only layout for Record: at a measured pixel the motion in x
/// and y, in z how much of it Motion Warp carries on (character.vert's Steadiness), and 1 in alpha.
inline constexpr vk::Format CharacterMotionFormat = vk::Format::eR16G16B16A16Sfloat;
vk::Image CharacterMotionImage();
vk::ImageView CharacterMotionView();
/// With CharacterMotion and Motion Warp, the blocks of CharacterBlockPixels by CharacterBlockPixels
/// of the scene's pixels where the Character list or an enemy may show, which Motion Warp copies
/// the world behind around: nonzero where a pixel's measured motion and its characters' depth of
/// at least 0.999 of the scene's are, as the scene's depth only grows nearer after Record.
/// R32Uint, in the general layout after Record of a drawn frame for the compute shader to read.
inline constexpr u32 CharacterBlockPixels = 32;
vk::ImageView CharacterBlocksView();
/// The device address of the clip history's half for the packet frame, which keeps the
/// Character list's clip positions for the next frame.
u64 ClipHistory(u64 frame);
/// Any thread: the vertices each half of the clip history holds.
u32 ClipRoom();
/// Render thread, before recording frame, with CharacterMotion: gives each half room for at
/// least vertices. The old halves stay until the frames before frame are done. True when the
/// history grew, which leaves the last frame's positions behind.
bool GrowClipHistory(u32 vertices, u64 frame);
/// Render thread: frees the halves the frames up to done no longer read.
void FreeClipHistories(u64 done);

} // namespace Gr2Port::Velocity
