// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The camera manager adds up the shakes the game started (landings, the shift's boost, attacks,
// scripts) into an offset and a turn. Stubs scale both where the gameplay and event cameras take
// them, so the pad still rumbles by the size of the game's own offset. One more scales the gameplay
// cameras' shake by speed, as in the shift's fall.
namespace Gr2Port::ScreenShake {

/// Hooks the gameplay and event cameras' shake, with the screen shake of the settings.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Any thread: the cameras' shake in percent of the game's own, from the next frame.
void Set(u32 percent);

} // namespace Gr2Port::ScreenShake
