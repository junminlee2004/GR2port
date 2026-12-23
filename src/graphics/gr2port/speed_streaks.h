// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// While Kat flies fast, the game holds an effect of white streaks (ef_pl_line_01) and one of flecks
// (ef_pl_deb_17) ahead of her, further the longer her way in this frame is. That suits 30 fps: at
// her top speed they start 22 m ahead there, but 4.5 m at 144 fps, where they are hardly seen. The
// hook here gives the game her way in a 30 fps frame.
namespace Gr2Port::SpeedStreaks {

/// Puts the streaks and flecks of Kat's flight as far ahead of her as in a 30 fps game.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::SpeedStreaks
