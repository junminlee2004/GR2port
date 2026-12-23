// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"
#include "graphics/gr2port/settings.h"

namespace Xbyak {
class CodeGenerator;
}

// How far the sun's shadows reach, by the Shadow Draw Distance and the shadow quality: the
// cascades' ends, which FUN_01421f60 copies from the scene's parameters each frame, and the
// distances past which casters are dropped, there and in FUN_014de070.
namespace Gr2Port::ShadowDistance {

/// Hooks the copy of the scene's shadow distances and the two casting tests, with the settings'
/// shadow distance and shadow quality.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Any thread: the casting share and cascade ends of quality from the game's next frame on.
void SetQuality(Settings::Quality quality);

/// Any thread: the first cascade that draws the simpler copies of static casters
/// (Meshes::Mesh::shadow_chunks): the last, and from Medium down the second.
u32 SimplerFrom();

} // namespace Gr2Port::ShadowDistance
