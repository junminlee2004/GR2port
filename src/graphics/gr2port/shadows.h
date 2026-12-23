// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/arch.h"
#include "graphics/gr2port/device.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/settings.h"

namespace Gr2Port {
class Memory;
}

// The key light's shadow cascades, drawn each frame from the scene packet's casters into the
// renderer's own depth maps with the game's cascade matrices and depth bias.
namespace Gr2Port::Shadows {

/// The game's cascade maps are all D16.
inline constexpr vk::Format DepthFormat = vk::Format::eD16Unorm;

/// Whether the shadow pass has a time budget, past which the rest of its vertices land outside the
/// maps (SHADOW_BUDGET): it takes a device clock and timestamps. Android, macOS and arm64 Linux go
/// without, as the clock read at each vertex is slow there.
inline bool Budgeted(const Device& device) {
#if defined(__ANDROID__) || defined(__APPLE__) || defined(ARCH_ARM64)
    return false;
#else
    return device.device_clock && device.timestamp_period != 0.0;
#endif
}

/// Render thread: creates the cascade maps, their sampler and set, the caster pipelines and, with
/// a budget, what measures it for frames_in_flight frame slots.
bool Start(const Device& device, Memory& memory, u32 frames_in_flight);

/// Render thread, after the device is lost and before Start runs again on a new one: drops the
/// maps of the lost device unmade, for Start to make new ones.
void DeviceGone();

/// Render thread, with the GPU idle: takes a shadow quality and makes the maps again when their
/// sizes differ. Off draws no casters. False, with all as it was, when the maps have no memory.
bool Choose(Settings::Quality quality);

/// Render thread, outside rendering: draws the casters of the packet at address, at offset in
/// buffer, as merged for scene ring slot scene_slot, into the cascades, for shaders to sample. slot
/// is the frame slot. With a query pool, writes a timestamp after each cascade from first_query.
void Record(vk::CommandBuffer cmd, const Scene::Header& header, const u8* packet, u64 address,
            vk::Buffer buffer, u64 offset, vk::QueryPool timestamps, u32 first_query, u32 slot,
            u32 scene_slot);

/// Render thread, once the GPU is done with frame slot slot: measures the device clock's rate
/// until the budget is known, and logs a pass that ran past it.
void Collect(u32 slot);

/// The set with the cascades for fragment shaders: the first two cascades at binding 0 as a
/// sampler2DArrayShadow and at 1 as a sampler2DArray of their depth; the last cascade at binding 2
/// as a sampler2DShadow and at 3 as a sampler2D.
vk::DescriptorSetLayout SetLayout();
vk::DescriptorSet Set();

} // namespace Gr2Port::Shadows
