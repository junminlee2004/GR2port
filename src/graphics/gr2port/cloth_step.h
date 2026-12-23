// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The game steps its cloth (skirts, aprons, capes, scarves) once a frame, by amounts made for a
// 30 fps frame. Here each step still runs for a whole 30 fps frame, from where the cloth and its
// wearer were one such frame ago, and the cloth moves by the frame's share of what it changed.
namespace Gr2Port::ClothStep {

/// Runs the steps of the game's cloth and scarves for the game step's time.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::ClothStep
