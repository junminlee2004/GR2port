// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The particle engine's draw items. Once a frame on the draw thread FUN_00768940 walks the list of
// effects and writes a draw item for each of an effect's draw nodes, reading a byte of the
// effect's emitter, the object at the effect's +0x10, for each. The main thread ends an effect in
// its own update, in FUN_00775da0 or FUN_00775cb0: it clears that pointer first and marks the
// effect dead after. The draw thread tests the mark once for an effect and the two take no lock,
// so an effect that ends while its items are written has no emitter, and the read of address 0x71
// then ends the game. The guard skips such an item and keeps what the effect held, for the log.
//
// The spawns. Each frame the main thread's FUN_007668b0 takes the queued effects and adds the
// record each emitter names to the frame's new effects, testing the emitter's flags alone. An
// emitter can name a record that the game has freed or given to another emitter, and the update
// then reads the freed record's empty definition: a read of address 0x28 or 0x8c ends the game.
// The guard refuses a spawn whose record has no definition or names another emitter, as the game
// refuses one whose hook point is gone.
//
// The distance limit. An emitter that spawns by the distance it moves gives one lot of particles
// for each of its own sizes it moves, and at most one lot in each step. The limit is made for a
// 30 fps frame: above it, a fast emitter reached it in more steps a second and left more particles.
// The stars of Kat's costume changes were four tenths more at 144 fps. The limit takes the step's
// share of a 30 fps frame, here for the emitters the CPU steps and in gpu_emitter_spawn.comp for
// the others.
namespace Gr2Port::EffectEmitter {

/// Hooks the read of the effect's emitter, the queue of effects to spawn and the limit of the
/// spawns by distance.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Draw thread: logs the items skipped and the spawns refused since the start, when there are
/// more than last time.
void Report();

} // namespace Gr2Port::EffectEmitter
