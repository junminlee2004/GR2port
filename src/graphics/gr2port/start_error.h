// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>

// Names a throw out of the graphics start (the GPU listing, the renderer's start) for the player,
// in the log and a dialog: the library whose code threw, the error and the step. The game ends.
namespace Gr2Port::StartError {

/// start's result. A throw that leaves start, or ends in terminate on its thread, ends the game.
/// step names what start does, in English, as it goes.
bool Run(const std::function<bool()>& start, const char* const& step);

} // namespace Gr2Port::StartError
