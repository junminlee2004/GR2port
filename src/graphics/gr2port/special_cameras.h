// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Two cameras turn by a step of the right stick each frame, made for 30 fps, and leave out the
// game's Camera Sensitivity: the Special Attack's flight, and Panther Mode with the Gravity Slide.
// The stubs fit the step to the frame rate, and the settings scale the flight's and Panther Mode's.
namespace Gr2Port::SpecialCameras {

/// Hooks both cameras' turns, with the sensitivities of the settings.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Any thread: the turn speeds of the Special Attack's flight and of Panther Mode, in percent of
/// the game's own, from the next frame.
void Set(u32 special_attack, u32 panther);

} // namespace Gr2Port::SpecialCameras
