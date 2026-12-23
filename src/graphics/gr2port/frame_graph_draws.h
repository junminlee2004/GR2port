// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The frame graph's draws and dispatches. Nothing reads the game's command buffers (GpuWrites makes
// their fences), so the draw loop and the binders and writers of the draws' state return at once.
// UiItems reads the screen drawing from its items; UiCapture makes that drawing's writers return.
namespace Gr2Port::FrameGraphDraws {

/// When the executable loads, with its base address. Stubs are written by c within capacity bytes
/// of its buffer.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::FrameGraphDraws
