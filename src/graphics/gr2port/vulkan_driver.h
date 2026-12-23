// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#ifdef __ANDROID__
#include <string>
#include <string_view>
#include <vector>

#include "graphics/renderer_vulkan/vk_common.h"

// The Vulkan driver of an Android phone: GR2port's own, the system's or one the player installed.
namespace Gr2Port {

/// Android's Vulkan loader for the renderer, opened once: the launcher asks for it (TurnipLoads)
/// before the renderer does. Null when none opened.
PFN_vkGetInstanceProcAddr AndroidLoader();

/// Which drivers AndroidLoader tried and which draws, for the log.
const std::string& OpenedDriver();

/// Whether Mesa's Turnip is the driver of a GPU the renderer's loader lists, for the launcher,
/// which shows Max GPU Clock before a device is made: found once, on an instance of its own.
bool TurnipLoads();

/// A driver the player installed from a package as libadrenotools' come, a ZIP of meta.json and the
/// library: its folder in the app's drivers folder, its name and its library's.
struct InstalledDriver {
    std::string folder;
    std::string name;
    std::string library;
};

/// The chosen driver that names the system's own.
inline constexpr std::string_view SystemDriver = "system";

/// The drivers the player installed, in the order they were installed.
std::vector<InstalledDriver> InstalledDrivers();

/// The name of GR2port's own driver for the device's GPU.
std::string_view BundledDriver();

/// The driver the renderer opens: empty for GR2port's own, SystemDriver, or an installed driver's
/// folder. The renderer's loader opens once, so a change takes effect when the app starts again.
std::string ChosenDriver();
bool ChooseDriver(std::string_view driver);

/// Deletes an installed driver; GR2port's own is chosen again in its place.
void DeleteDriver(std::string_view folder);

} // namespace Gr2Port
#endif
