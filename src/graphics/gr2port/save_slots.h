// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The Game Data saves past the game's 19, from GamePatches::FirstExtraSaveSlot on: the save list
// lists the slots the game holds for itself, and these saves' titles count from 20.
namespace Gr2Port::SaveSlots {

/// Hooks the save list's search and the maker of a save's title.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::SaveSlots
