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

// The game's deformed instances (SObj kind 0x19, 0x180 bytes): copies of a shape's vertex buffer
// that its compute deformers rewrite each frame. The renderer deforms copies of its own. An
// instance holds its handle at +0x13c, which no game code reads or writes.
namespace Gr2Port::Deformers {

/// The device addresses of an instance's vertex copy and of its state, 0 for none. Cloth's state is
/// a u32 set once the particles hold positions, the last frame it drew them in, padding to 32
/// bytes, then the Particle of soft_body.glsl per particle.
struct Copy {
    u64 vertices = 0;
    u64 state = 0;
};

/// Capture thread: the copy of the instance whose vertex buffer object is at vertex_buffer, of
/// mesh's shape, marked as used in frame. Zeros without room until Grow, or when its layout is not
/// its shape's. A shape without cloth gets state_bytes of zeroed state.
Copy Get(VAddr vertex_buffer, VAddr shape, const Meshes::Mesh& mesh, u64 frame,
         u64 state_bytes = 0);

/// Render thread: creates the deformer pipelines, the first block of the copies and the effector
/// grid.
bool Start(const Device& device, Memory& memory);

/// Capture thread, once a frame's capture is done: how many of the frame's instances found no
/// room for their copies.
u32 TakeRefused();

/// Render thread, before it draws a packet: adds a block of memory when copies found no room.
void Grow(u64 frame);

/// Render thread, after the device is lost and before Start runs again, with the capture held:
/// forgets every copy and buffer, so the next Get registers an instance again.
void DeviceGone();

/// Render thread, before the frame's draws: fills new instances' copies and frees those long
/// unused. Frames up to completed are done on the GPU; game_frame is the packet's frame.
void Update(vk::CommandBuffer cmd, u64 frame, u64 completed, u64 game_frame);

/// Render thread, outside rendering: runs the effector grid and the skin, SoftBody and blend jobs
/// of the packet at address. The cloth takes a step at each whole 30 fps frame within game_step,
/// the time since the last packet recorded in 30 fps frames.
void Record(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, float game_step);

/// The device address of the effector grid that Record fills for a packet with cloth or vegetation.
u64 GridAddress();

/// Any thread: the device address of the blended vertices, 0 before Start or without the speedups.
u64 BlendedAddress();

/// Render thread: gives the blended vertices room for vertices. False when no memory was left.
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
