// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/scene_ring.h"

namespace Gr2Port {
class Memory;
} // namespace Gr2Port

// The character, Lambert, world and shadow caster vertex programs' lists with their draws merged,
// on the render thread: a program writes the draws' 16-bit indices into one list of 32-bit
// indices, each with its record in the upper 16 bits, and a run of merged draws is one draw.
// Turnip runs a list's small draws one after another, each waiting out its programs' latency: as
// one draw, the Character list's forward pass at Jirga Para Lhao takes 0.92 ms where its hundred
// draws took 1.4.
namespace Gr2Port::MergedDraws {

/// Whether the device tests the world's triangles and draws those alone that can cover a pixel's
/// centre: an Adreno 6xx's fixed units take far longer over a triangle that draws nothing than its
/// programs take to find it out. With Turnip, on the Adreno 650.
bool TestsTriangles(const Device& device);

/// Creates the program that merges the lists, and the draws' slots, one per frame in flight.
bool Start(const Device& device, Memory& memory, u32 frames_in_flight);

/// Render thread, after the device is lost and before Start runs again on a new one: drops the
/// slots' buffers unmade, as they vanish with the device, so Record makes them anew.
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
