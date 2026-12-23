// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "common/types.h"
#include "launcher/input_config.h"

class QString;
class QWidget;

namespace Gr2Port::Launcher {

/// Shows the Key Bindings dialog over owner, opened on control_type, with the photo functions'
/// bindings from pad. No row takes a hotkey's or trophy_keys' keys. On OK, returns the edited keys
/// and writes the edited hotkeys to hotkeys.
std::optional<KeyBindings> EditKeyBindings(QWidget* owner, const KeyBindings& keys,
                                           u32 control_type, const PadBindings& pad,
                                           HotkeyInputs& hotkeys, std::string_view trophy_keys);

/// Shows the Button Bindings dialog over owner, opened on control_type, with pad buttons named as
/// layout's prompts show them ("xbox", "switch", ...). Returns the edited bindings on OK.
std::optional<PadBindings> EditPadBindings(QWidget* owner, const PadBindings& bindings,
                                           u32 control_type, std::string_view layout);

/// Waits for up to three keys, or pad buttons if pad is true, held together and let go. Returns
/// them as an input config line's inputs ("lctrl, t"), or empty when the countdown ends first.
std::string CaptureCombination(QWidget* owner, const QString& function, bool pad);

/// The text of an input config line's inputs ("l3, r3" -> "L3 + R3"), with pad buttons named as
/// layout's prompts show them.
QString CombinationText(std::string_view inputs, bool pad, std::string_view layout);

} // namespace Gr2Port::Launcher
