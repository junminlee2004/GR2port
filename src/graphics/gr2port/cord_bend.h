// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The game's Himo chains, which also make up some characters' hair, have a spring from each node to
// the node after next that closes a fixed share of the gap per step, so above 30 fps the hair
// whirls faster. The hook scales the share by the real time of the frame.
namespace Gr2Port::CordBend {

/// Hooks the Himo chain's spring. Returns whether it went in.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::CordBend
