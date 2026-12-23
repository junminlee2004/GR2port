// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/scene.h"

namespace Gr2Port {
class Memory;
}

// The volumetric fog, on the render thread: the game's cloud maps, the fog's density, darkness and
// sun shadow in cells over the view, the light they scatter toward the eye, and the pass that lays
// it over the scene.
namespace Gr2Port::Fog {

/// After Textures::Start and Shadows::Start: creates the volumes, sets and pipelines. The fog stays
/// off without storage images of 8-bit formats.
bool Start(const Device& device, Memory& memory, vk::Format scene_format);

/// Render thread, after the device is lost and before Start runs again: has the first frame clear
/// the new volumes and copy the game's noise again.
void DeviceGone();

/// Render thread, between frames: whether the sun's shadow pass runs.
void Choose(bool sun_shadow);

/// With the GPU idle: the images the apply passes read, behind for BehindSet's scene colour.
void Resize(vk::ImageView depth, vk::ImageView scene, vk::ImageView behind);

/// The fog's scattered light for shaders to sample in the general layout, null when it is off.
vk::ImageView ScatteredView();

/// Outside rendering, after Shadows::Record: fills the fog's cells for the packet at address and
/// leaves them for fragment shaders to sample. If moving is true, it also fills MovingView for a
/// compute shader to sample.
void RecordVolumes(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, bool moving);

/// The fog's shapes for Motion Warp, in the general layout (fog_scatter.comp's MOVING). Moves tells
/// whether the last RecordVolumes filled it.
vk::ImageView MovingView();
bool Moves();

/// Inside a rendering into the scene's colour, with the scene's depth readable: lays the fog over
/// the scene.
void RecordApply(vk::CommandBuffer cmd, u64 address, vk::Extent2D extent);

/// Whether the fog is ready, for RecordBehind: RecordApply then lays it over the scene.
bool BehindReady();

/// Inside a rendering into a copy's colour, with the scene's depth and colour readable: writes the
/// scene under the fog. If swapped is true, the scene's colour is Resize's behind.
void RecordBehind(vk::CommandBuffer cmd, u64 address, vk::Extent2D extent, bool swapped = false);

/// RecordBehind's set layout, and the set that reads Resize's behind as the scene's colour, for
/// fog_apply.frag's PANES program.
vk::DescriptorSetLayout ApplyLayout();
vk::DescriptorSet BehindSet();

/// Once per report: logs the fog's state and the packet's fog values.
void Log(const u8* packet);

} // namespace Gr2Port::Fog
