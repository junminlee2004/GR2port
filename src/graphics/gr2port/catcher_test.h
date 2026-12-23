// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"
#include "graphics/gr2port/device.h"

namespace Gr2Port {
class Memory;
}

// Faults made on purpose, to test the catcher, which must be on. GR2PORT_CATCHER_TEST names one,
// "name" or "name,frame", the game frame it comes at: stall and long-stall (the GPU), freeze (the
// game's draw thread), render, watch, or a death: crash, abort, terminate, exit, kill.
namespace Gr2Port::Catcher::Test {

/// Render thread, on each new device. The fault comes once a run.
void Start(Memory& memory);

/// The game's draw thread, as each of its frames begins.
void Game(u64 frame);

/// Render thread, as it begins the frame that draws game_frame.
void Render(u64 game_frame);

/// Render thread, outside a rendering, as the water pass begins.
void Gpu(const Device& device, vk::CommandBuffer cmd, u64 game_frame);

/// The catcher's watch, each time it looks.
void Watch();

} // namespace Gr2Port::Catcher::Test
