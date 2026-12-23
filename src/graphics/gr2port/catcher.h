// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <span>
#include <vector>

#include "graphics/gr2port/catcher_note.h"
#include "graphics/gr2port/device.h"
#include "graphics/gr2port/device_lost.h"

namespace Gr2Port {
class Memory;
}

namespace Gr2Port::Scene {
struct Header;
}

// GPU Crash Catcher, for players whose GPU device is lost or whose game stops: logs the loader, the
// GPUs and the system at the start, watches the GPU, the render thread and the game while it runs,
// and ends a lost device's report with what it saw.
namespace Gr2Port::Catcher {

/// What the render thread does.
enum class Call : u32 {
    Idle,
    Wait,
    Acquire,
    Record,
    Submit,
    Present,
    Count,
};

/// Before the instance: adds the extension of the driver's messages when the loader has it.
void ExtendInstance(std::vector<const char*>& extensions,
                    const vk::detail::DispatchLoaderDynamic& dispatch);

/// With the instance: logs the loader and every GPU, and takes the driver's messages.
void LogInstance(const Device& device);

/// Before the instance is destroyed: stops taking the driver's messages through it.
void InstanceGone(const Device& device);

/// With the device: logs the picked GPU in full, and the system around the process.
void LogDevice(const Device& device);

/// Render thread, for each device: starts the watch of the GPU, this thread and the game.
void Start(Memory& memory);

/// Render thread, after the device is lost: waits for the watch to end and drops the probe.
void DeviceGone();

/// Render thread: a frame begins.
void BeginFrame(const Scene::Header& header);

/// Render thread: what it does from here on. Does nothing with the catcher off.
void Enter(Call call);

/// The render thread waits for an earlier frame in steps of this many nanoseconds.
inline constexpr u64 WaitNs = 250'000'000;

/// Render thread: the driver answered that wait with "not yet".
void WaitAnswered();

/// Render thread: the frame ends; submitted says whether it went to the GPU, from slot.
void EndFrame(bool submitted, u32 slot);

/// Render thread: the GPU times of the frame that drew game_frame, the total first.
void FrameTimes(u64 game_frame, std::span<const double> ms);

/// Render thread: the end of a lost device's report.
void ReportLoss(const Device& device);

} // namespace Gr2Port::Catcher
