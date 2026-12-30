// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Some parts of Kat's moves, and of the moves of partners such as Raven, change by a fixed amount
// or fraction every frame, made for 30 fps: at 144 fps the hop of her Quake Stomp lost its speed in
// a fifth of the time, and Raven rose a meter less before a kick and hit the guard in front of its
// target. The hooks here scale each of them to the frame's share of a 30 fps frame.
namespace Gr2Port::KatSteps {

/// Makes the per-frame steps of Kat's and her partners' moves take the same time at every frame
/// rate.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::KatSteps
