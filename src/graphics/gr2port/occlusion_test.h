// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The game hides a model whose box tests as behind its occluders in a grid of 64x36 cells. A wider
// view widens each cell's angle, and models a cell wide beside a facade flicker as the view turns.
// So a view wider than the game's tests a finer grid, which keeps the angle. Far Environment detail
// above 100% shows smaller far models, and makes the grid 1.5 times finer again, twice at 400%.
namespace Gr2Port::OcclusionTest {

/// Hooks the game's occlusion grid and its test of a model.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::OcclusionTest
