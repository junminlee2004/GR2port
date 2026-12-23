// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Makes the gravity slide act as at the PS4's 30 frames a second at every frame rate: its
// steering, the pull that holds it to the ground, its bounce off a wall and the time a panel of
// glass takes to break under Kat. Each of them takes a step a frame in the game.
namespace Gr2Port::GravitySlide {

/// Hooks the steering and, at frame rates other than 30, the ground, the bounce and the glass.
/// Returns whether they went in.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::GravitySlide
