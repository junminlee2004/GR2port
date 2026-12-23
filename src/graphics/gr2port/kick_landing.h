// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// When a fully charged Surge Kick lands, the camera shakes for 0.2 s and then moves far out. 0.23 s
// after the impact Kat's gravity goes back to normal, which moves the camera back in. At 30 fps
// both timers end on the sixth frame, gravity first, so the camera does move out; at higher frame
// rates the second one ended later and undid it. The hooks here end both when a 30 fps game does.
namespace Gr2Port::KickLanding {

/// Keeps the order of the two timers of a Surge Kick's landing.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::KickLanding
