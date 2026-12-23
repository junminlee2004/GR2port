// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

namespace Gr2Port::Settings {
struct Values;
}

// A Graphics Settings row at the bottom of the pause menu's System Menu, and the page it opens,
// made of the game's own rows. Changes go to config.json as the page closes, and a message tells
// when some take effect only at the next start.
namespace Gr2Port::GraphicsMenu {

using FindTextFunction = u64 PS4_SYSV_ABI (*)(u64 texts, const char* key);
using DrawFunction = void PS4_SYSV_ABI (*)(u64 handle, u64 context);

/// The start of the keys of the menu's texts.
inline constexpr char KeyPrefix[] = "gr2port_gfx_";

/// Adds the row and its page to the System Menu. ExitRows' text and draw hooks call FindText and
/// AfterDrawClip.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// The record of a key that starts with KeyPrefix, made from a record that find gives, or 0.
u64 FindText(u64 texts, const char* key, FindTextFunction find);

/// After the game drew a clip with context: draws the menu's rows that follow that clip.
void AfterDrawClip(u64 handle, u64 context, DrawFunction draw);

/// Renderer: the vendor of its GPU, which decides whether the page offers DLSS.
void SetGpuVendor(u32 vendor);

#ifdef __ANDROID__
/// Whether Turnip draws: the launcher tells before the game starts, then the renderer's device.
/// Only then Max GPU Clock is listed.
void SetTurnip(bool draws);
#endif

/// The page's settings in its order, for a launcher that shows them: how many there are.
size_t SettingCount();

/// A setting's caption.
const char* SettingLabel(size_t setting);

/// The English names of a setting's choices with values.
std::vector<std::string> SettingNames(size_t setting, const Settings::Values& values);

/// The choice values hold.
int SettingChoice(size_t setting, const Settings::Values& values);

/// How many of the names a player can pick: all but the Preset's last, Custom.
int SettingPicks(size_t setting, const Settings::Values& values);

/// Whether a player can change the setting with values; otherwise it shows disabled.
bool SettingAvailable(size_t setting, const Settings::Values& values);

/// Gives values another choice of a setting, as Left and Right do on the page.
void ChooseSetting(size_t setting, Settings::Values& values, int choice);

/// What a setting does, in English: the page's tip.
const char* SettingTip(size_t setting);

} // namespace Gr2Port::GraphicsMenu
