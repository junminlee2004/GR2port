// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>

#include "common/types.h"
#include "graphics/gr2port/device.h"

namespace Gr2Port {
class Memory;
}

// The catcher's marks, on a device with VK_AMD_buffer_marker: the GPU writes a number as it reaches
// and as it finishes each draw and dispatch, so a stall's lines and a lost device's report name the
// calls it did not finish, with the state and the data they ran with.
namespace Gr2Port::Catcher::Marks {

/// With the device made, catcher on: its pipeline, draw and dispatch calls go through the marks.
void Install(Device& device);

/// Render thread, catcher on, on each new device: makes the marks' buffer and starts marking.
void Start(Memory& memory);

/// Render thread, after the device is lost: forgets its modules, pipelines and marks, and stops
/// marking until the next Start.
void DeviceGone();

/// Any thread, while the GPU stalls: the last calls the GPU finished and reached, in a line.
std::string DescribeProgress();

/// Render thread, in a lost device's report: the calls the GPU did not finish and the last one it
/// finished.
void Report();

} // namespace Gr2Port::Catcher::Marks
