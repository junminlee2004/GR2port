// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"
#include "graphics/gr2port/menu_kit.h"

namespace Xbyak {
class CodeGenerator;
}

// A Graphics Settings row at the bottom of the pause menu's System Menu, and the page it opens,
// made of the game's own rows. Changes go to config.json as the page closes, and a message tells
// when some take effect only at the next start.
namespace Gr2Port::GraphicsMenu {

/// The start of the keys of the menu's texts.
inline constexpr char KeyPrefix[] = "gr2port_gfx_";

/// Adds the row and its page to the System Menu. ExitRows' text and draw hooks call FindText and
/// AfterDrawClip.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// The record of a key that starts with KeyPrefix, made from a record that find gives, or 0.
u64 FindText(u64 texts, const char* key, MenuKit::FindTextFunction find);

/// After the game drew a clip with context: draws the menu's rows that follow that clip.
void AfterDrawClip(u64 handle, u64 context, MenuKit::DrawFunction draw);

} // namespace Gr2Port::GraphicsMenu
