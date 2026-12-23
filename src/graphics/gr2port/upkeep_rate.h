// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Each script state's garbage collector step, which the game runs once a frame and sizes for 30
// frames a second, runs at most 30 times a second, or at once when the state allocated a full step
// since its last. A state whose collection finished rests for a second, or until it allocated a
// full step: the game starts the next collection a frame later, and some 30 states that allocate
// next to nothing cost a tenth of its processor time at 30 frames a second. A collection takes a
// quarter of a second to 3 seconds, so what a script drops already waits that long.
// The resource table's sweep (FUN_0151c0b0) stays every frame. The entry of a cancelled movie menu
// that it has not freed a frame later makes the new menu wait on the update thread (FUN_01325490,
// FUN_01794590) for the old player's close, which the draw thread runs only after that update. It
// runs only when the table has an entry to free, which a faster walk of the table finds.
namespace Gr2Port::UpkeepRate {

/// Hooks the collector step and the table's sweep.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::UpkeepRate
