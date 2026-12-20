// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// An animation picks a character's eyes and mouth by number: one channel holds the number of the
// eyes' picture and one the number of the mouth's mesh, with a key for each 30 fps frame. The
// game blends all channels between two keys. At 30 fps each frame falls on a key, but above it
// the frames between two keys got a number between the two, so a blink from picture 1 to picture
// 8 flashed the pictures between them, and so did a mouth that talks. Here these two channels
// keep the last key's number until the next key.
namespace Gr2Port::FacePictures {

/// Reads the eyes' and mouth's channels of every animation at whole keys.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

} // namespace Gr2Port::FacePictures
