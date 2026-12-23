// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The cameras' obstacle test at any frame rate. FUN_0155e8c0 keeps a camera's eye on an obstacle
// that lies at most 0.1 m past the camera's distance of the frame before, so a player frees it by
// moving away faster than 3 m/s at 30 fps. The 0.1 m shrinks with the frame time to keep that
// speed.
namespace Gr2Port::CameraReach {

/// Hooks the obstacle test's comparison of the hit's distance.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::CameraReach
