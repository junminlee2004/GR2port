// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// FUN_00bb6080 hits a body part of an enemy. A part made by FUN_00ffef60 has no pause between hits,
// so a beam on it hits on every frame: above 30 fps such a contact lands 30 hits a second, as at
// the game's own rate. A hit that does not land takes the result of the last one that did.
namespace Gr2Port::PartHits {

/// Hooks the function that gives a hit to a body part. Returns whether it went in.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::PartHits
