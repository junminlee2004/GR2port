// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// FUN_008f6430 advances the playheads of Kat's motions by the game step in ticks of 1/3000 s. A
// motion that plays once drops what its last step has past its length, which above 30 fps stalls
// Kat's strides unevenly. The stub splits the rest of such a motion into equal whole steps.
//
// The next stride replaces the ended one at once. At 30 fps its first pose never shows; above, the
// jump to it does, so such a motion of Kat's fades in over one 30 fps frame.
//
// The next stride's first frame also stops the last one's sounds. Above 30 fps it comes sooner and
// cuts a breath short, so they stop one 30 fps frame into the new motion.
namespace Gr2Port::MotionEnds {

/// Makes motions that play once end on a frame, the motions that replace them fade in, and the
/// sounds of the replaced ones stop as at 30 fps.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::MotionEnds
