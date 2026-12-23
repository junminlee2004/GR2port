// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "common/types.h"

// The catcher's history: the last things that happened, each with its time and the game's frame,
// for a report. For code that needs nothing else of the catcher.
namespace Gr2Port::Catcher {

/// Whether the catcher runs, from the GPU Crash Catcher setting; set before the threads start.
inline bool On = false;
/// With On: also sends each draw of a multi-draw apart and keeps each call's state.
inline bool Max = false;

/// Any thread: what happened, of at most 63 characters, with a number of its own.
void Note(std::string_view what, u64 value);

/// With the catcher on, as the game reads pad number pad: notes the first pad's button changes.
void NotePad(int pad, u32 buttons);

/// The history, oldest first, each line with how long before now it was.
std::vector<std::string> History();

} // namespace Gr2Port::Catcher
