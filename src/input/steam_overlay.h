// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/// Steam's overlay under gamescope (SteamOS's Game Mode). Steam pauses only its own virtual pad
/// while the overlay has the input; GR2port reads the real pads for their motion sensors, so it
/// watches the overlay and holds the pads' input itself.
namespace Input::SteamOverlay {

/// Main thread, once the window is made: starts watching the overlay. Only under gamescope.
void Start();

/// Whether Steam's overlay has the input. The pads' events do not reach the game meanwhile.
bool HasInput();

} // namespace Input::SteamOverlay
