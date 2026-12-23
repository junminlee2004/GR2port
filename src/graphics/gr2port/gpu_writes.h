// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The memory writes the game asks of its GPU: at the end of the pipe or a shader, inline, or at a
// compute release. Nothing runs its command buffers, so each is made at once. The draw thread waits
// on each context's frame counter, and the movie decoder on its copy job's label.
namespace Gr2Port::GpuWrites {

/// Replaces the game's four writers.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::GpuWrites
