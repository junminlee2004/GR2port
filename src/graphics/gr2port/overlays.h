// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"

namespace Gr2Port {

/// Logs whether an overlay's hooks are in the process.
void LogOverlays();

/// Render thread, at start and now and then: once RTSS's hook is in the process, its opens of
/// display adapters other than the renderer's, named by PCI vendor and device, fail at once
/// instead of reaching Windows.
void KeepOverlayOffOtherAdapters(u32 vendor, u32 device);

/// Before the renderer's instance: keeps RTSS's Vulkan layer out of the process's instances. After
/// a driver fails vkCreateDevice the layer asks the loader for functions of the loader's own device
/// record, which faults in the loader; RTSS's hooks draw its overlay without the layer.
void KeepOverlayLayerOut();

} // namespace Gr2Port
