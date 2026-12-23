// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <SDL3/SDL_joystick.h>

// The button prompt layout that fits a connected pad.
namespace PromptPacks {

/// The layout of a pad. Empty for a PlayStation pad and for one that no layout is known for.
std::string LayoutOfPad(SDL_JoystickID id);

/// The button prompts GR2 shows on the launcher's Automatic setting while a pad plays: LayoutOfPad,
/// and "off" where that is empty, for the game's own PlayStation prompts.
std::string PadLayout(SDL_JoystickID id);

/// The layout of player 1's pad, else of the first pad with a layout. "off" for a PlayStation pad;
/// without a pad "keyboard", or "touchscreen" when Android's on screen controls are on.
/// If gyro is not null, it receives whether that pad has a gyro sensor.
std::string ConnectedPadLayout(bool* gyro = nullptr);

} // namespace PromptPacks
