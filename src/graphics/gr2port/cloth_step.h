// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Skirts, aprons, capes and scarves are grids of nodes that the game steps once a frame. A step is
// made for a 30 fps frame: its drag, its pulls towards the animated place, its link corrections
// and its waves are amounts for such a frame. Above 30 fps the cloth took more of these steps a
// second, so a skirt flapped faster and in smaller swings, and a scarf hung out of place.
// Here each step of the game still runs for a whole 30 fps frame, from where the cloth and its
// wearer were one such frame ago, so it makes the moves it makes at 30 fps. Its result tells how
// far the cloth gets from its animated place in a 30 fps frame, and the cloth moves by the
// frame's share of that. So the cloth moves smoothly at any frame rate and swings as it does at
// 30 fps.
namespace Gr2Port::ClothStep {

/// Runs the steps of the game's cloth and scarves for the game step's time.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::ClothStep
