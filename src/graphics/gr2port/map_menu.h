// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"
#include "graphics/gr2port/graphics_menu.h"

namespace Xbyak {
class CodeGenerator;
}

// A Back row in the map's quick menu, below Show World Map, that closes the quick menu as the
// cancel button does.
namespace Gr2Port::MapMenu {

/// The start of the keys of the row's texts.
inline constexpr char KeyPrefix[] = "gr2port_map_";

/// Hooks the map's frame, its end, and the quick menu's opening and selection.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// The record of a key that starts with KeyPrefix, made from the records that find gives, or 0.
u64 FindText(u64 texts, const char* key, GraphicsMenu::FindTextFunction find);

/// After the draw of a clip: draws the row with the quick menu's first row.
void AfterDrawClip(u64 handle, u64 context, GraphicsMenu::DrawFunction draw);

} // namespace Gr2Port::MapMenu
