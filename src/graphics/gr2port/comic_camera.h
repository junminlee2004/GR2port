// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The camera of a 3D comic page moves a fraction of the way to the new panel each frame, a fraction
// that grows to 1 over 10 frames from the 15th, and a last page waits 20 frames for its animation.
// These counts and fractions take the real frame's time, so a move takes as long at every rate.
namespace Gr2Port::ComicCamera {

/// Hooks the move's counts, fractions and gaps, and the last page's wait. They read the fps patch's
/// frame time, so only above 30 fps. Returns whether all hooks went in.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::ComicCamera
