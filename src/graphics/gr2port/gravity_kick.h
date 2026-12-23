// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Each frame the gravity kick sweeps that frame's path, the game step times Kat's velocity less
// 0.3 m, for the surface it lands on. A short step moves her less, which skips the sweep
// and the landing, so the sweep takes a step of at least the PS4's thirtieth of a second.
namespace Gr2Port::GravityKick {

/// Hooks the sweep's step. Returns whether the hook went in.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::GravityKick
