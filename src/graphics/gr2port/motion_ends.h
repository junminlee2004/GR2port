// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// FUN_008f6430 advances the playheads of Kat's motions by the game step in ticks of 1/3000 s, and
// FUN_010fb570 those of the other characters. A motion that plays once drops what its last step has
// past its length, which above 30 fps stalls their strides unevenly. The stubs split the rest of
// such a motion into equal whole steps.
//
// The next stride replaces the ended one at once. At 30 fps its first pose never shows; above, the
// jump to it does, so such a motion of Kat's fades in over one 30 fps frame.
//
// The next stride's first frame also stops the last one's sounds. Above 30 fps it comes sooner and
// cuts a breath short, so they stop one 30 fps frame into the new motion.
//
// The motions of a partner such as Raven move her too. The frame rate patches hold every motion's
// first 30 fps frame at its end, so each of Raven's strides took its first 0.2 m in one frame and
// stood still for the rest of that time, which made her hair twitch. Such a motion plays its
// first frame through instead.
namespace Gr2Port::MotionEnds {

/// Makes motions that play once end on a frame, Kat's motions that replace them fade in, the sounds
/// of the replaced ones stop as at 30 fps, and motions that move their character start evenly.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::MotionEnds
