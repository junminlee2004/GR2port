// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Event timelines at any frame rate. A timeline node (FUN_010f7320) counts whole frames of 1/30 s
// and samples its tracks only when the count moves. Here a playing node, and the demo actors placed
// from its tracks (FUN_010f18e0), sample every game frame at the count plus the part of a frame the
// frame rate patches keep. A node's camera applied before its first sample, which still holds the
// one it was created with, is replaced by the camera applied last.
namespace Gr2Port::Timeline {

/// Hooks the timeline player and the camera's application; the sampling between frames needs a
/// frame rate patch.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::Timeline
