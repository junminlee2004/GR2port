// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"
#include "graphics/gr2port/device.h"
#include "graphics/gr2port/pipeline.h"

namespace Gr2Port {
class Memory;
}

// The catcher's builds of the programs with loop limits count each time a loop stops at its limit,
// and the log says when the counts move. With the catcher off nothing here runs.
namespace Gr2Port::Catcher::Counts {

/// The offset of the counts' address, a catcher build's last push constant; also in
/// shaders/catcher.glsl.
inline constexpr u32 Offset = 120;

/// The push constant bytes of a catcher build, or bytes with the catcher off.
u32 PushBytes(u32 bytes);

/// With the device made, catcher on: the device's pipeline binds go through the counts.
void Install(Device& device);

/// Render thread, catcher on, on each new device: makes the counts' buffer.
void Start(Memory& memory);

/// Render thread, after the device is lost: forgets its pipelines and the counts its buffer held.
void DeviceGone();

/// A pipeline made from a catcher build: each bind of it sets its counts' address.
void Counting(const Pipeline& pipeline, vk::ShaderStageFlags stages);

/// Render thread: logs the counts when they moved, at most every two seconds.
void Log();

/// Render thread, in a lost device's report: the counts.
void Report();

} // namespace Gr2Port::Catcher::Counts
