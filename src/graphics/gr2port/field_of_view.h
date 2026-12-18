// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
}

// The camera manager blends the gameplay cameras into its output each frame, its field of view
// first. The HUD projects with the output, the manager copies it into the camera parameter block,
// and the render view and most projections take the block's. A stub scales the output's field of
// view after the manager keeps the game's own for its next blend, while no event camera, a
// timeline's or a script's, holds the view, so the gameplay cameras widen or narrow and keep their
// own changes, such as the zoom of a gravity float. The scripts' queries of whether an object is
// in view still project with the game's own field of view: some scenes wait for a character to
// walk out of the game's view and would never end in a wider one. The camera's screen effects
// (Camera.setScreenEffect), such as the red blur of Kat's failing sight, ride on the camera at the
// size that covers the game's own view, so their particles that ride with the camera draw with the
// game's own field of view.
namespace Gr2Port::FieldOfView {

/// The camera manager's screen effects at most.
inline constexpr size_t MaxScreenEffects = 3;

/// The particle emitters of the screen effects the camera manager moved in a frame, and the factor
/// of its view's projection's x and y scales that gives the game's own field of view's: none and 1
/// unless the view has the field of view the stub changed.
struct ScreenEffects {
    std::array<VAddr, MaxScreenEffects> emitters{};
    float scale = 1.0f;
};

/// Hooks the camera manager's output, its moves of its screen effects and the projection of the
/// scripts' view queries, with the field of view of the settings.
bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity);

/// The game's draw thread: the screen effects of the frame whose view, at view, it draws.
ScreenEffects ScreenEffectsOf(VAddr view);

/// Any thread: the gameplay cameras' field of view in percent of the game's own, from the next
/// frame.
void Set(u32 percent);

/// Any thread: the gameplay cameras' field of view as a share of the game's own.
float Scale();

} // namespace Gr2Port::FieldOfView
