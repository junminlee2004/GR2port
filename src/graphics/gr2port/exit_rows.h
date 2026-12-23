// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// An Exit to Desktop row below Return to Title on the pause menu's Save / Load page, and at the
// bottom of the title menu's list of either story. Each is one more of the game's own menu buttons,
// ticked and drawn after one of the game's rows, and asks through the game's Yes / No dialog.
namespace Gr2Port::ExitRows {

/// Adds the rows to the game's menus.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::ExitRows
