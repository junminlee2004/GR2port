// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Some rotations around Kat follow another one by a fixed part of the way each frame, made for 30
// fps: at 144 fps the scarf hardly trailed her turns, as it follows her body almost five times as
// fast there. The hooks here make each part the frame's share of that of a 30 fps frame.
namespace Gr2Port::TurnBlends {

/// Makes the rotations that follow Kat's take the same time at every frame rate.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::TurnBlends
