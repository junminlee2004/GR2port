// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The scene build tests what is in view in jobs of ~30 model set children, each child's subtree in
// the job that meets it. Here a walk of many children is cut into parts that every walking job
// takes before it ends, so the phase ends with all parts done; a walk outside the jobs waits.
namespace Gr2Port::ViewSplit {

/// Hooks the game's walk of a node's children.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::ViewSplit
