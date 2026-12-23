// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The area the player is in, at any far environment detail: the smallest whose box, grown by its
// margin, meets a box around the player. Weather and photo names follow it. The detail setting
// grows the margins, so this search uses those of the game's file and finds the stock area.
namespace Gr2Port::PlayerArea {

/// Replaces the game's search for the player's area, if the areas' margins are grown.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::PlayerArea
