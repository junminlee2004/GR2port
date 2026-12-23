// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The gravity slide's camera moves a fraction of the way to its place each frame, and it tilts with
// the right stick and swings into a turn by steps a frame. All of them take the real frame's time,
// so the camera follows a slide as at the PS4's 30 frames a second at every frame rate.
namespace Gr2Port::SlideCamera {

/// Hooks the camera's steps. They read the fps patch's frame time, so only at rates other than 30.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::SlideCamera
