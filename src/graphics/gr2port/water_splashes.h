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
namespace Gr2Port::WaterSplashes {

/// Limits the splashes of Kat's fast points in the water to the rate of a 30 fps game.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::WaterSplashes
