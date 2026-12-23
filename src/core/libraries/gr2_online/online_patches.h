// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// Code patches of the Gravity Rush 2 executable for served online content: without them a served
// challenge or notice ends in a double free, and two screens lack the player's own name.
namespace Libraries::Gr2Online::Patches {

/// Installs every patch that is not installed yet. Cheap once all are in. Called from the HTTP
/// library, which the game initialises before it asks the server for anything.
void Apply();

/// Recompiled mode, before the recompiled C loads for the executable at base: writes the sites that
/// get fixed bytes, except where a hook makes the function return at once (Apply).
void WriteSites(u64 base);

/// Recompiled mode, after that C loaded and before the hook code's does: hooks the sites that take
/// the player's name. c writes the stubs within capacity bytes of its buffer.
void HookNames(u64 base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Libraries::Gr2Online::Patches
