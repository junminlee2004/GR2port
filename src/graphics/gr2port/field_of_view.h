// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// A stub scales the camera manager's field of view after its blend of the gameplay cameras, unless
// an event camera (a timeline's or a script's) holds the view. The scripts' view queries and the
// camera's screen effects (Camera.setScreenEffect) keep the game's own field of view: some scenes
// wait for a character to leave it, and the effects are only large enough to cover it.
namespace Gr2Port::FieldOfView {

/// The camera manager's screen effects at most.
inline constexpr size_t MaxScreenEffects = 3;

/// The particle emitters of a frame's camera screen effects, and the factor of the view's x and y
/// projection scales that gives the game's own field of view: none and 1 for an unscaled view.
struct ScreenEffects {
    std::array<VAddr, MaxScreenEffects> emitters{};
    float scale = 1.0f;
};

/// Hooks the camera manager and the scripts' view queries, with the settings' field of view.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// The game's draw thread: the screen effects of the frame whose view, at view, it draws.
ScreenEffects ScreenEffectsOf(VAddr view);

/// Any thread: the gameplay cameras' field of view in percent of the game's, from the next frame.
void Set(u32 percent);

/// Any thread: the gameplay cameras' field of view as a share of the game's own.
float Scale();

} // namespace Gr2Port::FieldOfView
