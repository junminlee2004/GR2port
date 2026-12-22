// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// A character that follows a script's points, like Raven when she flees from Kat in "Wandering
// Heart", heads for a point that FUN_00d06c90 moves along the path in every frame: 0.005 of the
// path's time in each step, until the point is farther away than the character's speed takes it in
// the frame. Above 30 fps the first step already takes the point too far, so the character flies
// faster than the script asks. At 144 fps Raven flew a third faster, and her boost was weaker, as
// the script divides it by the speed it measures. The step follows the real time of the frame.
//
// The game also lets a character come at most 4 units in a frame, 120 units a second at 30 fps.
// That held Raven's boost to 80 units a second at 20 fps and to 60 at 15 fps, where she flies at
// 100 at 30 fps. Below 30 fps the limit follows the real time of the frame too.
namespace Gr2Port::PathSteps {

/// Hooks the step, and below 30 fps the limit. Returns whether the hooks went in.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::PathSteps
