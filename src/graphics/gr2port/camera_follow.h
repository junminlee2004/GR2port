// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The cameras follow Kat from where she was a frame ago and go a part of the way each frame, made
// for 30 fps. At 144 fps they kept up with a Lunar Style kick that leaves them 20 m behind at 30
// fps. The hooks here make them trail her by the same distance at every frame rate.
namespace Gr2Port::CameraFollow {

/// Hooks the cameras' steps. They read the fps patch's frame time, so only at rates other than 30.
void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::CameraFollow
