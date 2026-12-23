// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <string_view>
#include <vector>

#include "common/types.h"

// Under the keyboard prompts, the Control Layout page of GR2's System Menu is the keyboard's. The
// executable holds the ids of its three texts. The UI text files get keyboard versions under ids
// that differ in one character, which is switched in the executable with the prompts shown.
namespace PromptPacks::MenuText {

/// A text id in the executable; with Keyboard at `at` it is the keyboard text's id.
struct Id {
    std::string_view id;
    u32 at;
};
constexpr std::array<Id, 3> Ids{{
    {"ui_system_menu_header_2_3", 22},
    {"ui_system_menu_1_1_3", 17},
    {"ui_system_menu_2_1_3", 17},
}};
constexpr char Keyboard = 'k';

/// Adds the keyboard prompts' texts, with title as their words, to a UI text file of GR2. False
/// when the file is not as the game's are or holds such a text already; txb is unchanged then.
bool AddKeyboardTitle(std::vector<u8>& txb, std::string_view title);

/// Puts the game's Back prompt, the cancel button's icon and the word, in front of the key guides
/// of the menus where the cancel button goes back or closes the menu and no prompt says so, in
/// the UI text file txb of GR2 in language, spaced as the key guide spaces its prompts. False
/// when the file is not as the game's are; txb is unchanged then.
bool AddBackPrompts(std::vector<u8>& txb, std::string_view language);

/// The text files, by name before the language, with texts about Evade and the gravity styles.
constexpr std::array<std::string_view, 4> TouchPadFiles{"common", "ingame", "ep13", "sm39"};

/// The icon letters that SetTouchPadIcons writes. The game's texts use none of them.
constexpr char TapIcon = 'u';       // Normal Style in Type A, Evade in Type B to Type E.
constexpr char FlickUpIcon = 'w';   // Lunar Style in Type A.
constexpr char FlickDownIcon = 'x'; // Jupiter Style in Type A.

/// Gives the texts about Evade and the gravity styles icons of their own in place of the touch
/// pad's. False when none changed.
bool SetTouchPadIcons(std::vector<u8>& txb);

} // namespace PromptPacks::MenuText
