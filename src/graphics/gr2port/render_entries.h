// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The scene build makes each frame's render entries in 20 tasks: task i builds bins i, i + 20, ...
// (a bin: the entries in a row that share field +0x28), so the tasks end unevenly. Here each task
// takes the next bin no task took yet; each bin still runs whole in one task.
namespace Gr2Port::RenderEntries {

/// Hooks the game's render entry task.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::RenderEntries
