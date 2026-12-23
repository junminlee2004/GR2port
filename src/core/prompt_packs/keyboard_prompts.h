// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "common/types.h"

namespace PromptPacks {

/// A member: its archive's name and its path in the archive.
using MemberKey = std::pair<std::string, std::string>;
/// The bytes of members.
using MemberData = std::map<MemberKey, std::vector<u8>>;

} // namespace PromptPacks

// Keyboard button prompts that follow the player's bindings. The keyboard pack's textures are the
// game's with every key blank, and its slots.json says where each label goes and how it is drawn.
// Its control list of the pause menu has the sticks' lines 28 pixels higher than the game's.
namespace PromptPacks::Keyboard {

/// A key as a prompt shows it: a name, or a symbol of keyboard_symbols.h.
struct Label {
    std::string text;
    std::string symbol;
    // The pad's own colour of the letter (Xbox face buttons), in place of the slot's.
    std::optional<std::array<u8, 3>> rgb;
};

/// The label of each slot button ("cross", "R2", "Lstick", ...) and slot function ("gr2_evade",
/// "text_R2", ...) from input_config, the player's input config.
std::map<std::string, Label> BoundLabels(const std::filesystem::path& input_config);

/// The members the slots draw into, by lower-case archive and path. If keyboard is false, without
/// the slots marked keyboard_only.
std::set<MemberKey> Members(const std::filesystem::path& slots_json, bool keyboard);

/// Draws labels into members at the slots of slots_json, a dash for a button without one; font is
/// the game's DIN Round Bold. If only is given, draws just the textures that show those buttons,
/// on their copies in blank, without the keyboard_only slots: a pad layout has its own picture.
void Compose(const std::filesystem::path& slots_json, std::span<const u8> font,
             const std::map<std::string, Label>& labels, MemberData& members, u32 threads,
             const std::set<std::string>* only = nullptr, const MemberData* blank = nullptr);

} // namespace PromptPacks::Keyboard
