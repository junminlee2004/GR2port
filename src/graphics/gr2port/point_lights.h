// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/scene.h"

namespace Gr2Port {
class Memory;
} // namespace Gr2Port

// The view's point lights, on the render thread: the game's LightCompute lists the lights that
// reach into each cell of a grid over the view, and its lit programs read a pixel's cell.
namespace Gr2Port::PointLights {

/// Creates the grid and the program that fills it.
bool Start(const Device& device, Memory& memory, u32 frames_in_flight);

/// Render thread, after the device is lost and before Start runs again on a new one: the first
/// Record after it sets the new grid's lists empty.
void DeviceGone();

/// Outside rendering, before the passes that light with the point lights: fills the grid from the
/// packet's lights, when it has any. A grid whose cells had no room for some lights frames in
/// flight ago gives way to one with more entries to a cell. frame is the render frame, and the
/// frames up to completed are done.
void Record(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, u64 frame,
            u64 completed);

/// The grid's device address, laid out as Scene::LightGridHeader describes.
u64 GridAddress();

} // namespace Gr2Port::PointLights
