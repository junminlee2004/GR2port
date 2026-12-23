// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Native mouse look. FUN_0155be10 turns a camera's orientation by the right stick; its replacement
// runs it, then adds the mouse's movement: yaw about the camera frame's up axis and pitch about the
// camera's right axis, with the game's sensitivity and inversion. The gravity shift camera's frame
// is itself. The camera on foot, FUN_01567bd0, is turned the same way as it starts. At frame rates
// other than 30, the stick's turn of the shift camera also starts and stops as at 30 fps.
namespace Gr2Port::MouseCamera {

/// Replaces the game's camera turn with the one that adds the mouse.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::MouseCamera
