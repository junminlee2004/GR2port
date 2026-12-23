// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/scene.h"

namespace Gr2Port {
class Memory;
}

// The characters' ink lines, the game's G2_CH_Contour pass: each mesh's silhouette edges become
// ribbons, blended over the scene. A compute pass marks the edges, or with the experimental
// speedups lists them, and the vertex program draws their ribbons.
namespace Gr2Port::Contours {

/// Creates the pipelines and the first buffers.
bool Start(const Device& device, Memory& memory, vk::Format color_format, vk::Format depth_format);

/// Render thread, after the device is lost: forgets its buffers, for Start and Hold to make anew.
void DeviceGone();

/// Outside a rendering, after the deformers: marks the outlines' edges that give a ribbon, or with
/// the experimental speedups lists them. The packet is at address and at offset in buffer.
void RecordEdges(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, vk::Buffer buffer,
                 u64 offset);

/// Inside the scene's forward rendering, after RecordEdges: draws the packet's outlines. If carried
/// (FrameGeneration::CarriedView) is set, the lines mark their pixels in it for Motion Warp.
void Record(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, vk::Buffer buffer,
            u64 offset, vk::Extent2D extent, vk::ImageView carried);

/// Render thread, before frame: gives the buffers room for the outlines and triangles of packets
/// with room, in new buffers when they have less. False when no memory was left.
bool Hold(const Scene::Room& room, u64 frame);

/// Render thread: frees the buffers replaced before the frames up to done.
void Free(u64 done);

} // namespace Gr2Port::Contours
