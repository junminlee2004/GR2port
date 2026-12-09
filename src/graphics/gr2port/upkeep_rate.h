// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Two upkeep jobs run once a game frame, sized for the PS4's 30: a garbage collector step of each
// script state, and a sweep of the resource table for entries to free. At a higher frame rate they
// cost the update step's threads that much more for the same garbage. Here they run at most 30
// times a second each, as on the PS4; a script state that allocated a full step since its last
// step still steps at once.
namespace Gr2Port::UpkeepRate {

/// Hooks the collector step and the sweep job.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::UpkeepRate
