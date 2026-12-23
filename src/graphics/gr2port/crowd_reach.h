// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The game's crowd spawns within 55 m of the player on each side and is drawn within 80 m of the
// eye: two values of mob_value.evd, loaded once at the start, that GamePatches::CrowdScale grows.
namespace Gr2Port::CrowdReach {

/// Hooks the load of the crowd's values when the crowd reaches farther than the game's own.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::CrowdReach
