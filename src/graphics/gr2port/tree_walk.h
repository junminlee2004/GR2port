// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The update step's object tree jobs walk each object's children over a linked list, and every link
// waits for memory. This walk loads a child's next sibling while the child's subtree runs.
namespace Gr2Port::TreeWalk {

/// Replaces the game's walk of an object's subtree.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::TreeWalk
