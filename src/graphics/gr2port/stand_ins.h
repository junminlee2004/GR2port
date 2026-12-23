// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Where a letter or a view has something to tell Kat, the game's script InfoActorFixCommon.lua
// starts a man of the type no_model and makes him invisible two 30 fps frames later: before he is
// first drawn at 30 fps, but too late at a higher rate.
namespace Gr2Port::StandIns {

/// Makes the men of the type no_model invisible before they start.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::StandIns
