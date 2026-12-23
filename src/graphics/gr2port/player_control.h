// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The player's controls, which FUN_008f6430 runs each frame. The keyboard's functions and prompts
// follow their control type, kept for the next start, and the gravity style. The camera and motion
// sensitivities are the settings', and a pick on the System pages changes the settings.
namespace Gr2Port::PlayerControl {

/// Observes the player's controls and the System pages' values.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::PlayerControl
