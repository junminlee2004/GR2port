// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/// Steam's overlay under gamescope, as in SteamOS's Game Mode: the Steam menu, the Quick Access
/// Menu and the keyboard. Steam pauses its own virtual pad while the overlay has the input, but
/// GR2port reads the gamepads themselves for their motion sensors, so it watches the overlay as
/// gamescope does and holds the pads' input itself.
namespace Input::SteamOverlay {

/// Main thread, once the window is made: under gamescope, starts watching Steam's overlay;
/// elsewhere does nothing.
void Start();

/// Whether Steam's overlay has the input. The pads' events do not reach the game meanwhile.
bool HasInput();

} // namespace Input::SteamOverlay
