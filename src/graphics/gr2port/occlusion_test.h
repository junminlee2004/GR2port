// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The game hides a model whose box tests as behind its occluders in a grid of 64x36 cells, each
// holding the farthest of the nearest occluder depths at four points of it. A cell spans a fixed
// share of the view, so a wider view widens its angle and models a cell wide beside a facade, such
// as a window or a gas canister, test as behind it in some views and not in others, and flicker
// as the view turns. A view wider than the game's own builds and tests a finer grid instead, with
// each cell's angle at the game's. Far Environment detail above its own brings smaller far models
// to the test, and makes the grid 1.5 times finer again up to 200%, and twice at 400%.
namespace Gr2Port::OcclusionTest {

/// Hooks the game's occlusion grid and its test of a model.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::OcclusionTest
