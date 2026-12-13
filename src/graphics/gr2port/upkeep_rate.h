// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// A garbage collector step of each script state runs once a game frame, sized for the PS4's 30. At
// a higher frame rate it costs the update step's threads that much more for the same garbage. Here
// it runs at most 30 times a second, as on the PS4; a script state that allocated a full step since
// its last step still steps at once.
// The resource table's sweep (FUN_0151c0b0) still runs every frame. The demo manager cancels the
// movie menu and reserves it again a frame later; an entry the sweep has not freed by then is still
// loaded, so the new menu starts at once on the update thread (FUN_01325490) and waits there
// (FUN_01794590) for the old player's close, which the draw thread runs only after that update.
namespace Gr2Port::UpkeepRate {

/// Hooks the collector step.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::UpkeepRate
