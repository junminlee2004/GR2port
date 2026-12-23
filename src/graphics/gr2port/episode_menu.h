// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

union SDL_Event;

namespace Input {
class GameController;
}

namespace Xbyak {
class CodeGenerator;
}

// The keyboard and mouse in the game's two debug episode selects. A select moves its cursor with
// D-pad up and down, or ten rows with L1 and R1, goes in with right and back with left. While it
// shows, keys, clicks and the wheel press those buttons in place of their own bindings.
namespace Gr2Port::EpisodeMenu {

/// With either episode select switch on, observes the debug print.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Game thread: the player's controls run in this frame.
void OnPlayerControls();

/// Event thread: while the select shows, a key, click or wheel step presses its pad button; a later
/// release lets it go. Returns whether the event was taken.
bool OnInput(const SDL_Event& event, Input::GameController* controller);

} // namespace Gr2Port::EpisodeMenu
