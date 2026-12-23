// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The game starts every sound effect and voice with a pre-delay of 1/6 s, which SNDX counts down
// each 1/30 s. The picture comes two frames after the game logic, so above 30 fps it gains on the
// sound; the pre-delay is shorter by that gain.
namespace Gr2Port::SoundDelay {

/// Above 30 fps: shortens the game's pre-delay of sound effects and voices as the picture gains.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::SoundDelay
