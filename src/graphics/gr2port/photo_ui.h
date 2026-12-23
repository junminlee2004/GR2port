// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"
#include "graphics/gr2port/graphics_menu.h"

namespace Xbyak {
class CodeGenerator;
}

// Hide UI, L3 + R2 on a pad, hides photo mode's screen drawing over the picture, all but the
// gesture window, until the next press or until the camera is put away. The filter is off while it
// is hidden. The pause menu, Change Costumes, Collection and Picture Roll bring it back while they
// show. The left control list gets a row for Hide UI and one for Rotate Camera (PhotoTilt).
namespace Gr2Port::PhotoUi {

/// The start of the keys of the added rows' texts.
inline constexpr char KeyPrefix[] = "gr2port_photo_";

/// At the executable's load.
void Install(VAddr module_base);

/// Adds the Hide UI and Rotate Camera rows to the control list. ExitRows' text hook calls
/// FindText.
bool AddRow(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Sends every draw item of the draw thread through UiItems::RunItem. While the screen drawing is
/// hidden, the gesture window's items keep their draws.
bool RouteItems(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// The record of a key that starts with KeyPrefix, made from a record that find gives, or 0.
u64 FindText(u64 texts, const char* key, GraphicsMenu::FindTextFunction find);

/// Any thread: whether the camera is out.
bool CameraOut();

/// The filters of photo mode.
inline constexpr u32 Filters = 5;

/// Notes the camera each frame of photo mode, for Filter.
bool WatchCamera(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Any thread: the filter the player picked while the camera is out, else Filters. Hide UI gives
/// Filters too: the viewfinder's filter would stand alone as a square in the middle of the screen.
u32 Filter();

/// Input handling, at a press of Hide UI: while the camera is out and neither the pause menu nor a
/// window of the camera shows, hides the screen drawing over the picture or shows it again.
void ToggleHidden();

/// After each of the game's pad reads: shows the screen drawing again once the camera is away.
void OnPadRead();

/// Any thread: whether the screen drawing over the picture is hidden, which it is not while the
/// pause menu, Change Costumes, Collection or Picture Roll shows.
bool Hidden();

/// On the draw thread, once it has read the frame of a context: forgets the gesture window's items
/// in the pool with the context's number, as the pool's memory is used again.
void ForgetItems(u32 context);

} // namespace Gr2Port::PhotoUi
