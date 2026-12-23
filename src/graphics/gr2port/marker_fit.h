// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The game places a marker, such as a waypoint, at the point of its 1920 x 1080 canvas where the
// marked object appears. The canvas keeps 16:9 in the middle of other screens, so a marker's offset
// grows by the inverse of the fit scale, and the game's bounds test passes a marker's elements.
namespace Gr2Port::MarkerFit {

/// What a marker's draws hold in the last column of their matrix's third row, a row the programs
/// that place the screen drawing do not read.
inline constexpr float DrawTag = -7654321.0f;

/// Hooks the calls that place the markers' layouts and name plates. Returns whether all went in.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Sets the scale the screen drawing fits the screen by. Without a successful Install, does
/// nothing.
void SetFitScale(std::array<float, 2> fit_scale);

} // namespace Gr2Port::MarkerFit
