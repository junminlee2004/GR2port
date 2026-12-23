// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common/types.h"
#include "input/game_functions.h"

// The launcher's lines of the input config: deadzones, touch pad swipes, keys and pad buttons.
namespace Gr2Port::Launcher {

inline constexpr int DeadzoneLow = 1;
inline constexpr int DeadzoneHigh = 127;
/// The highest minimum deadzone of a trigger: one below the highest maximum.
inline constexpr int TriggerDeadzoneHigh = DeadzoneHigh - 1;

/// The input config's names of the sticks, then of the triggers, in the order of Deadzones.
inline constexpr std::array<std::string_view, 4> AxisNames{"leftjoystick", "rightjoystick", "l2",
                                                           "r2"};
/// The first trigger's place in AxisNames.
inline constexpr size_t FirstTrigger = 2;

/// The minimum and maximum deadzone of each stick and trigger.
using Deadzones = std::array<std::array<int, 2>, AxisNames.size()>;

/// The deadzones of the input config the game writes, in the order of AxisNames.
inline constexpr Deadzones DefaultDeadzones{{{25, 127}, {15, 127}, {1, 127}, {1, 127}}};

/// The "analog_deadzone = axis, min, max" lines. An axis without one keeps the parser's 1 and
/// 127.
Deadzones ReadDeadzones(const std::filesystem::path& file);

/// A line to write, and the start of the line it replaces, without its comment and spaces.
struct ConfigLine {
    std::string prefix;
    std::string line;
};

std::vector<ConfigLine> DeadzoneLines(const Deadzones& deadzones);

ConfigLine TouchSwipeLine(bool on);

/// Whether the input config turns touch pad swipes on: its last touchpad_swipe_enabled line.
bool ReadTouchSwipe(const std::filesystem::path& file);

/// The keys and the pad buttons that open the trophy list in the game; empty for none.
using TrophyListInputs = std::array<std::string, 2>;

/// The inputs of the global input config's trophy list hotkeys: their last lines.
TrophyListInputs ReadTrophyList(const std::filesystem::path& file);

std::vector<ConfigLine> TrophyListLines(const TrophyListInputs& inputs);

/// Replaces the input config's lines that start with each prefix; adds the missing ones at the end.
bool SaveConfigLines(const std::filesystem::path& file, const std::vector<ConfigLine>& changes);

/// The input config key name of each Input::GameFunctions function, in its order; empty for none.
using KeyBindings = std::vector<std::string>;

/// GR2port's default keys.
KeyBindings DefaultKeyBindings();

/// The keys of the input config's gr2_ lines; the default keys when it has none.
KeyBindings ReadKeyBindings(const std::filesystem::path& file);

/// Writes the gr2_ lines, in place of the keyboard and mouse lines for the pad inputs the functions
/// use.
bool SaveKeyBindings(const std::filesystem::path& file, const KeyBindings& keys);

/// The inputs of each Input::KeyboardHotkeys entry, in its order; empty for none.
using HotkeyInputs = std::vector<std::string>;

HotkeyInputs DefaultHotkeys();

/// Each hotkey's last line, or its default input where the config has none, as the game adds it.
HotkeyInputs ReadHotkeys(const std::filesystem::path& file);

std::vector<ConfigLine> HotkeyLines(const HotkeyInputs& inputs);

/// The input config name of the trophy list's keyboard hotkey, for InputOwner.
inline constexpr std::string_view TrophyListName = "hotkey_trophy_list";

/// The English label of the game function, keyboard hotkey or trophy list key that has the same
/// inputs, other than the one whose input config name is skip; empty when none has them.
std::string_view InputOwner(std::string_view inputs, const KeyBindings& keys,
                            const HotkeyInputs& hotkeys, std::string_view trophy_keys,
                            std::string_view skip);

/// By the input config's names: the pad button that presses each PlayStation button ("cross" ->
/// "r1"), the button each back paddle presses as well ("lpaddle_high" -> "cross"), and each photo
/// function's compact binding ("l3,r2"). One left out or empty has none.
struct PadBindings {
    std::map<std::string, std::string, std::less<>> buttons;
    std::map<std::string, std::string, std::less<>> paddles;
    std::map<std::string, std::string, std::less<>> photo;
};

/// The defaults of Input::PadBindings; the back paddles press nothing.
PadBindings DefaultPadBindings();

/// The input config's controller lines for those buttons; the defaults when it has none.
PadBindings ReadPadBindings(const std::filesystem::path& file);

/// Writes the controller lines in place of the old ones.
bool SavePadBindings(const std::filesystem::path& file, const PadBindings& buttons);

/// The PlayStation button a function is on in a control type, or empty when the type uses a
/// stick, a touch pad flick or a button held with another.
std::string_view GameButton(const Input::GameFunctions::Function& function, u32 type);

/// The input config name of a photo function's pad binding, after its key line's
/// ("gr2_hide_ui" -> "gr2_hide_ui_pad"); empty for a function without one.
std::string PhotoName(const Input::GameFunctions::Function& function);

} // namespace Gr2Port::Launcher
