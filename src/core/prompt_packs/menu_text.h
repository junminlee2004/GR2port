// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <string_view>
#include <vector>

#include "common/types.h"

// The Control Layout page of GR2's System Menu under the keyboard prompts, where it is the mouse
// and keyboard's page. The game's executable holds the text ids of the page's title and of its
// entry in the menu, plain and chosen. Each UI text file gets a copy of those three texts with the
// keyboard prompts' words, under the id that differs in one character, and the prompts shown
// decide which of the two characters the executable's id has.
namespace PromptPacks::MenuText {

/// A text id as the executable holds it. With Keyboard in the place of the character at `at`, it
/// is the id of the keyboard prompts' text.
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

/// The key guides, the line of button prompts at the bottom of a menu, of the menus where the
/// cancel button goes back or closes the menu and no prompt says so.
constexpr std::array<std::string_view, 27> BackIds{
    "ui_keyguide_mission_01",     "ui_keyguide_mission_02",     "ui_keyguide_mission_05",
    "ui_keyguide_mission_06",     "ui_keyguide_mission_07",     "ui_keyguide_menu_01",
    "ui_keyguide_system_01",      "ui_keyguide_system_03",      "ui_keyguide_system_menu_02",
    "ui_keyguide_system_00",      "ui_keyguide_talisman_eq_01", "ui_keyguide_talisman_eq_02",
    "ui_keyguide_talisman_eq_03", "ui_keyguide_talisman_eq_04", "ui_keyguide_powerup_02",
    "ui_keyguide_map_01",         "ui_keyguide_map_02",         "ui_keyguide_mission_03",
    "ui_keyguide_costume_01",     "ui_keyguide_dokan_menu_01",  "ui_keyguide_kagu_01",
    "ui_keyguide_ranking_01",     "ui_keyguide_ranking_02",     "ui_keyguide_chosen_01",
    "ui_keyguide_info_spec_01",   "ui_keyguide_info_spec_03",   "ui_keyguide_info_spec_04",
};

/// The key guides of BackIds whose last prompt, the options button's, says Back in most languages
/// while the button returns to the game, as the Japanese texts say: the prompt takes the words of
/// the language's Return to Game (ui_keyguide_system_01).
constexpr std::array<std::string_view, 5> ReturnIds{
    "ui_keyguide_mission_01", "ui_keyguide_mission_02", "ui_keyguide_mission_05",
    "ui_keyguide_mission_06", "ui_keyguide_mission_07",
};

/// The languages, as the UI text files name them, whose map key guide (ui_keyguide_map_01) nearly
/// fills the key guide's line, 1612 units at most: the Back prompt does not fit in front of it.
constexpr std::array<std::string_view, 10> FullMapLanguages{"bp", "ca", "es", "fr", "it",
                                                            "mx", "nl", "pl", "pt", "ru"};

/// Puts the game's Back prompt, the cancel button's icon and the word, in front of the key guides
/// of BackIds in the UI text file txb of GR2 in language, spaced as the key guide spaces its
/// prompts. False when the file is not as the game's are; txb is unchanged then.
bool AddBackPrompts(std::vector<u8>& txb, std::string_view language);

/// The text files, by name before the language, with texts about the touch pad's functions: Evade
/// and the gravity styles, which the touch pad has in some control types.
constexpr std::array<std::string_view, 4> TouchPadFiles{"common", "ingame", "ep13", "sm39"};

/// The letters of the icons SetTouchPadIcons gives the texts. The game's texts have the touch pad's
/// letter for the same icon, and no letter of these in any language.
constexpr char TapIcon = 'u';       // Normal Style in Type A, Evade in Type B to Type E.
constexpr char FlickUpIcon = 'w';   // Lunar Style in Type A.
constexpr char FlickDownIcon = 'x'; // Jupiter Style in Type A.

/// Gives the texts of a text file of GR2 about Evade and the gravity styles icons of their own in
/// place of the touch pad's, which the texts about pressing it keep. False when none changed.
bool SetTouchPadIcons(std::vector<u8>& txb);

} // namespace PromptPacks::MenuText
