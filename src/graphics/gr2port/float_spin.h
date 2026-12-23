// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// FUN_008e1b80 turns Kat in the air on each game step by three angles in radians. The frame rate
// patches multiply two of them by the game step's time in code caves. The stub here multiplies the
// third, the lean from the stick's forward and back, by that time in 30 fps frames.
namespace Gr2Port::FloatSpin {

/// Scales Kat's turn in the air by the game step's time.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::FloatSpin
