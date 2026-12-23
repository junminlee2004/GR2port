// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The tables the engine's manager fills for the particles' simulation, one of effects and one of
// owners: which of their lines a fill wrote, so that only those are zeroed and copied.
namespace Gr2Port::ParticleTables {

/// The manager's ring of slots, each with its two tables: the next slot, then their count.
inline constexpr u64 ManagerRing = 0x6f8;
/// An owner: two words, the effect's number first.
inline constexpr u64 OwnerBytes = 8;

/// The data of one of the engine's buffer objects, or 0.
VAddr BufferData(VAddr buffer_object);

struct Tables {
    VAddr effects;
    VAddr owners;
};
/// The tables of a slot of the manager's ring.
Tables TablesOf(VAddr manager, u32 slot);

/// At the executable's load: hooks the fills, the zeroing and the freeing of the tables. Without
/// these the capture reads the whole of the tables each frame.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// Draw thread: copies the first bytes of both tables into the packet.
void Write(u8* packet, const Tables& tables, u64 effect_bytes, u64 owner_bytes);

} // namespace Gr2Port::ParticleTables
