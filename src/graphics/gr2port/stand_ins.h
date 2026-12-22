// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Where a letter or a view has something to tell Kat, the game's script InfoActorFixCommon.lua
// starts a man all the same, of the type no_model, waits two 30 fps frames and makes him invisible.
// At 30 fps that is before he is first drawn. At 144 fps he showed for 3 frames after a save had
// loaded.
namespace Gr2Port::StandIns {

/// Makes the men of the type no_model invisible before they start.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::StandIns
