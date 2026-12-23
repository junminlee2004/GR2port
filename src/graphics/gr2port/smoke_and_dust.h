// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// With the smoke and dust off, FUN_014a6990, which makes an effect from its file name's hash, gets
// the empty name's hash for SmokeEffects::Files and makes none. Loads into the effect registry keep
// theirs: an entry without an effect stays loading, and a race against several ghosts waits on it.
namespace Gr2Port::SmokeAndDust {

/// With the settings' smoke and dust off, puts the switch in front of the game's effect spawn.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::SmokeAndDust
