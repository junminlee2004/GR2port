// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"
#include "graphics/gr2port/device.h"

// When a frame's two presents show; frame_generation.h declares what the renderer calls of it.
namespace Gr2Port::FrameGeneration {

/// With frame generation on: starts from the frame time of frame_rate, the game's highest rate.
void StartPacing(const Device& device, u32 frame_rate);

/// For the frame being recorded: the time between its presents and Motion Warp's share, half the
/// frame time and half the motion. Timed, the whole refreshes nearest that and their share of the
/// frame time, so that the generated frame shows where things are when it shows.
void PlanPresents();

/// The planned share of the frame's motion that Motion Warp goes on by.
float MotionShare();

} // namespace Gr2Port::FrameGeneration
