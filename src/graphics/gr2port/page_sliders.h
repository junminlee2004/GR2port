// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <string_view>

#include "common/types.h"
#include "graphics/gr2port/menu_kit.h"

namespace Xbyak {
class CodeGenerator;
}

// More rows on two pages of the System Menu, sliders and a switch, made with the game's recipes for
// its own. A page lists its own sliders and the added rows, as many at a time as it has places,
// beside a scroll bar. A value acts at once and goes to config.json when the page closes.
namespace Gr2Port::PageSliders {

/// The start of the keys of the sliders' captions, before the English caption, and the key of
/// the record they take their style from: the game's Camera Sensitivity.
inline constexpr std::string_view KeyPrefix = "gr2port_gfx_slider_";
inline constexpr char ModelKey[] = "ui_system_menu_1_5_2";

/// Hooks the pages' frames.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// As the System Menu makes its rows: makes the added rows for system.
void MakeRows(u64 system);

/// Whether the added rows loaded, or there are none to wait for.
bool RowsLoaded();

/// Once the System Menu placed its rows: hangs the added ones, hidden, on their pages.
void Hang(u64 system);

/// Before the System Menu's rows take a slide: as a page slides in, its list shows its top.
void BeforeSlide(u64 system, u32 mode);

/// After the System Menu's rows took a slide: the added rows of the page on screen take it too.
void Slide(u64 system, u32 mode);

/// After the game drew the clip the System Menu's own rows draw after: draws the added rows
/// of the page on screen.
void Draw(u64 system, u64 context, MenuKit::DrawFunction draw);

/// Before the System Menu ends its rows: ends the added ones.
void End(u64 system);

} // namespace Gr2Port::PageSliders
