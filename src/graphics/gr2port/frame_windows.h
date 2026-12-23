// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Short windows in the game's code that assume 30 fps frames: the counts of frames an enemy stands
// on a moving platform and Dusty follows one, a run's ledge window, the job queues' time while the
// world is stopped, and a bird's speed.
namespace Gr2Port::FrameWindows {

/// Above 30 fps: hooks the windows. Returns whether all went in.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::FrameWindows
