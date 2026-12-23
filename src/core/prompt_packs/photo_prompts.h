// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/types.h"
#include "input/pad_bindings.h"

// The photo mode's prompts of Hide UI, Open Collection, Open Picture Roll and Rotate Camera, drawn
// again when their pad bindings are not those of the pack's art: the two buttons' icons joined by
// a plus, a back paddle as a shoulder key with its name.
namespace PromptPacks::Photo {

/// The members of the photo mode's icons that Compose reads and draws.
std::vector<std::string> Members();

/// Whether layout's art (layouts as in Pad::Labels) shows other buttons than photo binds.
bool Changed(std::string_view layout, const Input::PadBindings::Map& photo);

/// Whether a binding of photo names a back paddle.
bool UsesPaddle(const Input::PadBindings::Map& photo);

/// A member of the game's archive, by path, as the layout's pack leaves it.
using Read = std::function<std::optional<std::vector<u8>>(const std::string& path)>;

/// A shoulder key with text on it, as the photo mode's L1 icon: 128 x 128 RGBA8 rows.
using ShoulderKey = std::function<std::optional<std::vector<u8>>(const std::string& text)>;

/// The icons, by member path, of the functions whose binding layout's art does not show, drawn
/// again; blank for a function without a binding.
std::map<std::string, std::vector<u8>> Compose(std::string_view layout,
                                               const Input::PadBindings::Map& photo,
                                               const Read& read, const ShoulderKey& shoulder_key);

} // namespace PromptPacks::Photo
