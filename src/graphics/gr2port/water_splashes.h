// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Kat's water pass FUN_01527a30 makes a splash on every frame for each point of hers faster than 2,
// which suits 30 fps: at 240 fps eight times as many pile up into a white cloud. The stubs here
// let a fast point make one in each 30 fps frame of game time. Slower points have a limit already.
// The pass also makes a big splash as she lands in water, for her speed as her feet go under. At
// 30 fps that is the frame that stops her fall. At 144 fps she has stood still for five frames by
// then and there was no splash, so off 30 fps a landing has the speed of the fall before it.
namespace Gr2Port::WaterSplashes {

/// Gives Kat's splashes in the water the number and size they have in a 30 fps game.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::WaterSplashes
