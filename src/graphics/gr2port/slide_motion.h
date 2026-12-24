// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The game gives the pad's motion nothing to do in a Gravity Slide. With this on, leaning the pad
// to a side steers the slide as the left stick does.
namespace Gr2Port::SlideMotion {

/// Hooks the slide's update and takes the setting.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Any thread: whether the pad's motion steers from the next frame on.
void Set(bool on);

} // namespace Gr2Port::SlideMotion
