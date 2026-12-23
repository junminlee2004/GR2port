// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstring>

#include "common/types.h"

// Reads and writes of the game's memory.
namespace Gr2Port {

/// A value of the game's memory.
template <typename T>
T Load(VAddr address) {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(T));
    return value;
}

/// Writes a value into the game's memory.
template <typename T>
void Store(VAddr address, T value) {
    std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(T));
}

/// A value at an offset of a game object.
template <typename T>
T Field(const u8* object, u32 offset) {
    T value;
    std::memcpy(&value, object + offset, sizeof(value));
    return value;
}

/// Writes a value at an offset of a game object.
template <typename T>
void SetField(u8* object, u32 offset, T value) {
    std::memcpy(object + offset, &value, sizeof(value));
}

} // namespace Gr2Port
