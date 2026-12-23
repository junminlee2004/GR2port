// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"

// The game's clock values that the hooks read, by GoldHEN address.
namespace Gr2Port {

/// The game step's time in seconds, a float; 0 while the game stands still.
inline constexpr VAddr StepTime = 0x1efb104;
/// From the fps patches: the length of this frame in 30 fps frames, a float, at most 1 above
/// 30 fps and at most 2 below. Slow motion and a stopped clock leave it alone. 0 without a patch.
inline constexpr VAddr FrameShare = 0x1f7c600;
/// From the fps patches: how far into the next 30 fps frame the game is, 0 to 1, a float.
inline constexpr VAddr FramePhase = 0x1f7c604;
/// From the fps patches: the flag of a frame that completes a 30 fps frame.
inline constexpr VAddr WholeFrame = 0x1f7c608;
/// From the fps patches, below 30 fps: the 30 fps frames this frame completes, 0 to 2, a dword.
inline constexpr VAddr CompletedFrames = 0x1f7c654;

} // namespace Gr2Port
