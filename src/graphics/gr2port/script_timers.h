// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Timers of the game's scripts that count calls. A script function that runs once a frame and
// adds a constant to a counter keeps its speed of 30 frames a second: each frame the constant
// becomes its value times the game step in thirtieths of a second.
namespace Gr2Port::ScriptTimers {

/// Hooks the game's Lua function loader and its release of a function, and with SkipCountdownPatch
/// the countdown. The loader's hook also lets the world close while a photo ghost is being made.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Once a frame, any thread: gives every loaded timer's constant the frame's value.
void OnFrame();

/// At any frame rate but 30 fps, after Install: hooks the scripts' wait, setTransform and vector
/// length, so frame counts, cage steps and the passes of a few functions step on frames that
/// complete a 30 fps frame.
void InstallFrameCounts(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Each frame, after the scripts: places each moving cage between its last two steps, by how far
/// the frame is into its 30 fps frame, and counts the time the characters move.
void AfterScripts();

} // namespace Gr2Port::ScriptTimers
