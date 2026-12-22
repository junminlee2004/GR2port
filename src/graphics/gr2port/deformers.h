// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"
#include "graphics/gr2port/device.h"

namespace Gr2Port {
class Memory;
}

namespace Gr2Port::Meshes {
struct Mesh;
}

namespace Gr2Port::Scene {
struct Header;
}

// The game's deformed instances (SObj kind 0x19, 0x180 bytes): a copy of a shape's vertex buffer
// that the game's compute deformers rewrite each frame. The renderer keeps its own copy of each
// and runs its own deformers on it. An instance holds its handle at +0x13c, which no game code
// reads or writes; the capture registers an instance the first time it meets it.
namespace Gr2Port::Deformers {

/// The renderer's copy of a deformed instance: the device addresses of its vertex data and, when
/// it has any, of its state. A shape with cloth holds its particles' state there (a u32 the write
/// pass sets once the particles hold positions, the last frame it drew them in, padding to 32
/// bytes, then five float4 each, the Particle of soft_body.glsl).
struct Copy {
    u64 vertices = 0;
    u64 state = 0;
};

/// Capture thread: the renderer's copy of the deformed instance whose vertex buffer object is at
/// vertex_buffer, a copy of mesh's shape, usable from the frame being captured; zeros when the
/// copies have no room for it until Grow makes some, or the instance's layout is not its shape's.
/// The capture's frame marks the instance used. A shape without cloth gets state_bytes of zeroed
/// state with its first copy.
Copy Get(VAddr vertex_buffer, VAddr shape, const Meshes::Mesh& mesh, u64 frame,
         u64 state_bytes = 0);

/// Render thread: creates the deformer pipelines, the first block of the copies and the effector
/// grid.
bool Start(const Device& device, Memory& memory);

/// Capture thread, once a frame's capture is done: how many of the frame's instances found no
/// room for their copies.
u32 TakeRefused();

/// Render thread, before it draws a packet: adds a block for the copies that found no room, as
/// large as all the blocks before it or as the largest of those copies. frame is the render frame.
void Grow(u64 frame);

/// Render thread, after the device is lost and before Start runs again on a new one, with the
/// capture held: drops the outgrown blended vertices unmade, as they vanish with the device, and
/// forgets every instance's copy, so the next Get registers it again.
void DeviceGone();

/// Render thread, before the frame's draws: records the copies that fill new instances' copies,
/// and frees the copies of instances unused for a while once the frames that may draw them are
/// done. Frames up to completed are done on the GPU; game_frame is the packet's frame.
void Update(vk::CommandBuffer cmd, u64 frame, u64 completed, u64 game_frame);

/// Render thread, outside rendering: runs the packet's effector grid, skin jobs and SoftBody jobs,
/// in the game's order, and its blend jobs, and makes the copies visible to vertex shaders. The
/// packet is at address. The cloth takes a step at each whole 30 fps frame of the game's time
/// within game_step, the time since the last packet recorded in 30 fps frames.
void Record(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, float game_step);

/// The device address of the effector grid that Record fills for a packet with cloth or vegetation.
u64 GridAddress();

/// Any thread: the device address of the blended vertices that Record fills from a packet's blend
/// jobs, 0 before Start or without the experimental speedups.
u64 BlendedAddress();

/// Render thread: gives the blended vertices room for vertices, in a new buffer when they have
/// less. The buffers they had stay until no packet names them. False when no memory was left.
bool HoldBlended(u32 vertices);

struct Stats {
    /// Instances with a copy, and the bytes of the copies.
    u32 instances;
    u64 resident_bytes;
    /// Captures of instances that found no room for their copies, and the bytes and count of the
    /// blocks the copies share.
    u32 pending;
    u64 block_bytes;
    u32 blocks;
    /// Instances whose layout is not their shape's, and copies freed after going unused.
    u32 unsupported;
    u32 retired;
};
Stats TakeStats();

} // namespace Gr2Port::Deformers
