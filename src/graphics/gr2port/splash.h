// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"

namespace Gr2Port {
class Memory;
class Swapchain;
} // namespace Gr2Port

// The game's boot picture, sce_sys/pic1.png, which the window shows until the renderer's first
// frame, with the pipeline builds' progress in white at the top left. A thread of its own presents
// it with copies alone, so a pipeline the driver takes minutes over does not hold it back.
namespace Gr2Port::Splash {

/// Render thread, with the device idle: creates the swapchain, shows the picture and starts the
/// thread. Until End only that thread uses the queue, the swapchain and the objects given here.
void Show(const Device& d, Memory& memory, Swapchain& swapchain, vk::CommandPool pool,
          vk::CommandBuffer cmd, vk::Fence done, vk::Semaphore acquired);

/// Render thread, before its first frame or when it gives up: stops the thread and frees the
/// picture, with done signalled. Does nothing when the splash is not shown.
void End();

} // namespace Gr2Port::Splash
