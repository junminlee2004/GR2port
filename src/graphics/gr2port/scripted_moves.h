// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Scripts set a moving object's world position once per 30 fps frame. Above 30 fps, in the frames
// between, the camera would aim at the object's falling body and jump. Those frames get an eased
// position instead, which the camera reads and the body moves toward at its 30 fps speed.
namespace Gr2Port::ScriptedMoves {

/// Hooks the script function that sets a world position, and the game's frame after its scripts
/// and after its camera. Returns whether all three went in.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::ScriptedMoves
