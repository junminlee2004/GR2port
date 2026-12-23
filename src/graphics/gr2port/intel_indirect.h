// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"

namespace Gr2Port {
class Memory;
}

// Intel's Windows driver queues a command buffer's indirect draws and dispatches, 48 bytes each. It
// writes the queue, rounded up to 16 entries, into a 64 KiB block before a command that would take
// it to 1364, so more than 1360 entries overrun the block. The guard keeps the queue within 1360.
namespace Gr2Port::IntelIndirect {

/// With the device made: on Intel's Windows driver, the device's renderings, indirect draws and
/// indirect dispatches go through the guard from here on.
void Install(Device& device);

/// Render thread, once, before the first frame: makes the draws of no vertices that the guard
/// pads the queue with. False when their buffer failed.
bool Start(Memory& memory);

} // namespace Gr2Port::IntelIndirect
