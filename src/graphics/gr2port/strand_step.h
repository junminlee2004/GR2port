// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The game's step of strands such as a braid or twin tails (FUN_014f66b0), whose rates are made for
// a 30 fps frame. The step runs with the rates, waves and links of its own share of that frame.
namespace Gr2Port::StrandStep {

struct Stubs {
    const void* wave;
    const void* drag;
};

/// Writes the stubs of the step's hooks to c, which has room for them.
Stubs WriteStubs(VAddr module_base, Xbyak::CodeGenerator& c);

/// Hooks the step, with the stubs that WriteStubs wrote.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity, const Stubs& stubs);

} // namespace Gr2Port::StrandStep
