// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// A view's render entries take their room from two pools, the items' and the constants', with one
// locked add of the pool's cursor per entry, and write it as the memory holds it. Here a thread
// that builds render entries takes room a chunk at a time and zeroes each chunk first: the zeroing
// loads the chunk's cache lines as one stream, and the entry's writes find them in the cache.
namespace Gr2Port::PoolChunks {

/// Makes the game's entry makers take their room from the calling thread's chunks.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// The calling thread starts to build render entries of view, with no chunk of its pools yet.
void Begin(u64 view);

/// The calling thread has built its render entries: it takes room as the game does.
void End();

} // namespace Gr2Port::PoolChunks
