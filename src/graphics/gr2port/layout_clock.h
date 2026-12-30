// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// A layout animation's clock counts whole ticks of 1/3000 s and rounds each frame's time to a whole
// count, which changes the animation's speed above 30 fps. The rounding takes the fps patch's
// running share of a 30 fps frame in place of one half, so the count follows the real time. The fps
// patch holds some clips on whole 30 fps frames; only one that moves a texture offset stays held.
namespace Gr2Port::LayoutClock {

/// Hooks the rounding of a layout animation's step, the ticks its clip is sampled at and the two
/// speeds of a comic page's caption.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::LayoutClock
