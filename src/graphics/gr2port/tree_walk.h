// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The update step's object tree jobs walk each object's children one list link at a time, and
// every link and child waits for memory. Here the same walk loads a child's next sibling while the
// child's own subtree runs.
namespace Gr2Port::TreeWalk {

/// Replaces the game's walk of an object's subtree.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::TreeWalk
