// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The game's menus and title screen (FUN_01397200) and its comic pages (FUN_017772a0) turn with the
// pad's tilt alone. When player 1's pad has no gyro, or there is no pad, the right stick, which the
// mouse moves there, tilts them too, at full deflection as far as they go.
namespace Gr2Port::StickTilt {

/// Replaces the game's tilts with the ones that add the right stick.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Any thread: whether a comic page ran its update in the last 200 ms. The mouse then tilts the
/// page through the right stick, and does not turn a camera behind it.
bool ComicPageShown();

} // namespace Gr2Port::StickTilt
