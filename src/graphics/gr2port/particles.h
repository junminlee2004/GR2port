// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/scene_ring.h"

namespace Gr2Port {
class Memory;
struct Image;
} // namespace Gr2Port

// The game's particle system. Its compute programs run on the renderer's own copies of the pool
// each frame, from the packet's input, and its draws read the pool.
namespace Gr2Port::Particles {

/// After Textures::Start: creates the sets and starts building the pipelines on their own thread,
/// since the programs are large. The system stays off until they are ready.
bool Start(const Device& device, Memory& memory, vk::Format scene_format, vk::Format depth_format);

/// Render thread, after the device is lost and before Start runs again: forgets what Resize and the
/// frames made. The next frames make the pool and copy the library, the noise and the curves again.
void DeviceGone();

/// Any thread: takes a copy of a curve for the atlas: columns columns of the game's 64 rows, at
/// texels with pitch texels a row, for the descriptions from destination on.
void QueueCurve(u32 destination, u32 columns, VAddr texels, u32 pitch);

/// With the GPU idle: points the system at the scene's depth and the world's albedo surface, and
/// makes its copies of them, the scene's in phase 1 of lender's memory (Memory::CreateImageIn), and
/// the half-size targets in phase 2 of half_lender's.
bool Resize(vk::ImageView depth, vk::ImageView albedo, vk::Extent2D extent, const Image& lender,
            const Image& half_lender);

/// Render thread, between frames: whether the distortion passes, which bend the scene's copy, draw.
void Choose(bool distortion);

/// Whether the scene's depth holds a frame and is readable before this frame's world.
bool DepthReady();

/// Outside rendering, with the last frame's depth readable: copies what changed in the effect
/// library and the curves, and simulates game_frames game frames of the packet at address, which is
/// at offset in buffer.
void RecordSimulation(vk::CommandBuffer cmd, const Scene::Header& header, const u8* packet,
                      u64 address, vk::Buffer buffer, u64 offset, u64 game_frames);

/// Outside rendering, after the simulation and before the shadows and the surfaces: lists the
/// instances of the debris draws that may land in their view, which their programs draw from, and
/// writes the draws' commands for those. packet_commands holds the packet's commands.
void RecordCompaction(vk::CommandBuffer cmd, const Scene::Header& header, const u8* packet,
                      const SceneRing::Commands& packet_commands, u64 address);

/// Outside rendering, after the simulation and before SelfTranslucent: finds which sprites and
/// models may land in their view, and where. The draws after it take their commands from this, and
/// the half target's passes keep to where they land.
void RecordViews(vk::CommandBuffer cmd, const Scene::Header& header, const u8* packet,
                 const SceneRing::Commands& packet_commands, u64 address);

/// Inside SelfTranslucent's rendering, with its viewport set: draws the items of its three
/// passes, each where the stencil holds its value.
void RecordSelfTranslucent(vk::CommandBuffer cmd, const Scene::Header& header, const u8* packet,
                           u64 address, vk::Buffer buffer, u64 offset);

/// Inside a cascade's rendering, with its viewport and depth bias set: draws the items of that
/// cascade.
void RecordShadows(vk::CommandBuffer cmd, const Scene::Header& header, const u8* packet,
                   u64 address, vk::Buffer buffer, u64 offset, u32 cascade);

/// Inside the rendering of the world's surfaces, with its viewport set: draws the mesh particles.
void RecordSurfaces(vk::CommandBuffer cmd, const Scene::Header& header, const u8* packet,
                    u64 address, vk::Buffer buffer, u64 offset);

/// Outside rendering, between the world's surfaces and the mesh particles, with depth, the image of
/// Resize's view, an attachment before and after: copies the frame's extent of it for the next
/// frame's collisions, as the game's BackupCollisionBuffer does.
void RecordCollision(vk::CommandBuffer cmd, const Image& depth, vk::Extent2D extent);

/// Outside rendering, after the simulation and with the albedo surface Resize named readable:
/// tints each object by the albedo under it in the last frame's quarter copy, as the game's
/// ExtractEmitterColor does.
void RecordEmitterColors(vk::CommandBuffer cmd, const Scene::Header& header, u64 address);

/// Outside rendering, after the simulation and before the frame's surfaces draw: makes the game's
/// BackupColorBuffer copy, a quarter of the last frame's albedo in size. If drawn is true,
/// RecordEmitterColors follows, and the copy is made only if an object will read it.
void RecordColorBackup(vk::CommandBuffer cmd, const Scene::Header& header, bool drawn);

/// The groups of passes the scene draws: the fog's low path draws its opaque pass with the opaque
/// draws and its others after TransparentBg, before the fog; the high path draws after the fog.
enum class Group {
    LowOpaque,
    LowTransparent,
    AfterFog,
};

/// Whether the packet holds draws of group's passes.
bool HasDraws(const Scene::Header& header, const u8* packet, Group group);

/// Outside rendering, after the frame's particles: draws the motion and depth of the sprites that
/// move with their emitter, for Motion Warp (FrameGeneration::BeginSpriteMotion).
void RecordSpriteMotion(vk::CommandBuffer cmd, const Scene::Header& header, const u8* packet,
                        u64 address, vk::Buffer buffer, u64 offset);

/// Outside rendering, with the scene's colour an attachment and depth readable, as it leaves them:
/// draws the packet's items of group's passes in the game's order. With half_resolution_particles,
/// AfterFog's draws draw at half the scene's size and blend into it.
void RecordDraws(vk::CommandBuffer cmd, const Scene::Header& header, const u8* packet, u64 address,
                 vk::Buffer buffer, u64 offset, vk::ImageView scene, const Image& depth,
                 vk::Extent2D extent, Group group);

} // namespace Gr2Port::Particles
