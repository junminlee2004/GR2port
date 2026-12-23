// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Fixes to the game's particle effects.
//
// Draw items: each frame the draw thread's FUN_00768940 reads the byte at +0x71 of an effect's
// emitter, the pointer at the effect's +0x10, for each draw item. The main thread ends an effect
// in FUN_00775da0 or FUN_00775cb0 without a lock: it clears the pointer, then marks the effect
// dead, so the read can be of address 0x71, which ends the game. The guard skips the item and
// keeps what the effect held, for the log.
//
// Spawns: each frame the main thread's FUN_007668b0 adds the record each queued emitter names to
// the new effects. If the game has freed that record or given it to another emitter, a read of
// address 0x28 or 0x8c ends the game. The guard refuses a spawn whose record has no definition or
// names another emitter, as the game refuses one whose hook point is gone.
//
// Distance limit: an emitter that spawns by the distance it moves gives at most one lot of
// particles a step, made for 30 fps, so a fast one leaves more particles at a higher rate. The
// limit takes the step's share of a 30 fps frame, here for the emitters the CPU steps and in
// gpu_emitter_spawn.comp for the others.
namespace Gr2Port::EffectEmitter {

/// Hooks the read of the effect's emitter, the queue of effects to spawn and the limit of the
/// spawns by distance.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Draw thread: logs the items skipped and the spawns refused since the start, when there are
/// more than last time.
void Report();

} // namespace Gr2Port::EffectEmitter
