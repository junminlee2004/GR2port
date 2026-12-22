// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The area of the world the player is in, at any far environment detail. The game takes the
// smallest area whose box, grown by the margin within which the area shows its detailed models,
// meets a box around the player. The weather around the camera follows that area (the rain of Jirga
// Para Lhao's lower town, the dust of its other districts), and a photo keeps its name. The far
// environment detail grows the margins, so the game would find the player in areas hundreds of
// metres away: at 400 percent the lower town's rain fell in the middle town. The search here uses
// the margins of the game's file and finds the area it finds at 100 percent.
namespace Gr2Port::PlayerArea {

/// Replaces the game's search for the player's area, if the areas' margins are grown.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::PlayerArea
