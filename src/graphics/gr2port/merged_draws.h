// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/scene_ring.h"

namespace Gr2Port {
class Memory;
} // namespace Gr2Port

// The character, Lambert, world and shadow caster lists with their draws merged: a program writes
// the draws' 16-bit indices into one list of 32-bit indices, each with its record in the upper 16
// bits, and a run is one draw. Turnip waits out the programs' latency for every small draw.
namespace Gr2Port::MergedDraws {

/// Whether the device draws only the world's triangles that can cover a pixel's centre: an Adreno
/// 6xx with Turnip, whose fixed units take longer over an empty triangle than a program that tests
/// it.
bool TestsTriangles(const Device& device);

/// Creates the program that merges the lists, and the draws' slots, one per frame in flight.
bool Start(const Device& device, Memory& memory, u32 frames_in_flight);

/// Render thread, after the device is lost: forgets the buffers, which Memory::DestroyAll destroys.
void DeviceGone();

/// Outside rendering, before the passes that draw the lists: merges the lists of packet_commands,
/// those of the packet in scene ring slot slot, with the draws of frame slot frame_slot, whose
/// last frame is done.
void Record(vk::CommandBuffer cmd, const Scene::Header& header,
            const SceneRing::Commands& packet_commands, u32 slot, u32 frame_slot);

/// Outside rendering, after Record and the deformers and before the passes that draw the lists,
/// with the frame's view of extent and its jitter set: where the device tests triangles, leaves out
/// those of the world's draws that draw nothing. address is the packet's.
void RecordDrawn(vk::CommandBuffer cmd, const Scene::Header& header, u64 address,
                 vk::Extent2D extent);

/// Inside rendering, with a pipeline of the list's vertex program bound: draws list as merged for
/// scene ring slot slot.
void Draw(vk::CommandBuffer cmd, Scene::DrawList list, u32 slot);

/// Inside a cascade's rendering, with a pipeline of the caster vertex program bound: draws caster
/// list list of cascade cascade as merged for scene ring slot slot. With own, the runs draw first
/// and then the casters on their own with own bound once: own has the bound pipeline's layout,
/// and its vertex program takes a caster's record from the base instance alone (OWN_DRAW). A
/// shadow map holds each texel's nearest depth whatever the order of its draws.
void DrawCasters(vk::CommandBuffer cmd, u32 cascade, u32 list, u32 slot, vk::Pipeline own = {});

} // namespace Gr2Port::MergedDraws
