// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The people Kat's gravity catches turn by an angle, and rise and fall by an amount, that the game
// makes for a 30 fps frame and adds every frame. The stubs scale each by the game step's time in
// 30 fps frames:
//   FUN_0109cb20  a sway that follows the task's clock, the rise and the fall
//   FUN_0109d030  a steady turn once the person is in the field for half a second
//   FUN_00be33b0  a tilt that fades, for another kind of person, the rise and the fall
//   FUN_00c02370  a steady tumble, for a third kind, the rise and the fall
namespace Gr2Port::MobFloat {

/// Scales the turns, the rise and the fall of the floating people by the game step's time.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::MobFloat
