// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#ifdef __ANDROID__
#include <string>

#include "graphics/renderer_vulkan/vk_common.h"

// The Vulkan driver of an Android phone: device.h declares what the launcher asks of it.
namespace Gr2Port {

/// Android's Vulkan loader for the renderer, opened once: the launcher asks for it (TurnipLoads)
/// before the renderer does. Null when none opened.
PFN_vkGetInstanceProcAddr AndroidLoader();

/// Which drivers AndroidLoader tried and which draws, for the log.
const std::string& OpenedDriver();

} // namespace Gr2Port
#endif
