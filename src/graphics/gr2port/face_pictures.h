// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// An animation picks a character's eyes and mouth by number, in two channels with a key for each
// 30 fps frame. Above 30 fps the game blends between two keys, which flashes wrong eyes and mouths:
// these two channels keep the last key's number until the next key.
namespace Gr2Port::FacePictures {

/// Reads the eyes' and mouth's channels of every animation at whole keys.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::FacePictures
