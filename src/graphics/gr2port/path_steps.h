// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// A character that follows a script's points, like Raven in "Wandering Heart", heads for a point
// that FUN_00d06c90 moves each frame, by steps of 0.005 of the path's time, until it lies farther
// than the character goes in the frame. Above 30 fps the first step already takes it too far, and
// the character flies too fast, so the step follows the real time of the frame.
//
// The game also lets a character come at most 4 units in a frame, 120 a second at 30 fps, which
// slows Raven's 100 a second below 30 fps. There the limit follows the real time too.
namespace Gr2Port::PathSteps {

/// Hooks the step, and below 30 fps the limit. Returns whether the hooks went in.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::PathSteps
