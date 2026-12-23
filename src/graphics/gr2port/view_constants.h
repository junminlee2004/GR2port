// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>

#include "common/types.h"
#include "graphics/gr2port/capture_writer.h"

// The constants of the frame's passes, which the capture takes from the view and the frame graph.
namespace Gr2Port::Capture {

/// Writes the cascades into the packet's shadow block and the header's cascade fields.
void WriteShadows(VAddr view, u8* packet, Writer& writer);

/// The sky of the game's sky pass: the two heaviest skies of the view's list with a cube map,
/// blended by weight. With no sky the pass fills the scene with the background colour.
void WriteSky(VAddr frame_graph, VAddr view, u8* packet, Writer& writer);

/// The values the game's exposure, Tonemap and Composite passes set up on the draw thread after the
/// capture, all from the view.
void WriteGrade(VAddr view, u8* packet);

/// ExtractEmitterColor's constants: FUN_014b3f50 transposes the view's matrix and its projection
/// and repeats them, and FUN_014a7350 takes a quarter of the render size, which the frame graph's
/// targets hold at +0x92d0.
void WriteParticleColorScene(VAddr view, u8* packet);

/// What the game's LightCompute, LightPass, IBL and Resolve passes take from the view, and its
/// point lights, whose count it returns. The cascades' projections start from view space.
u32 WriteLight(VAddr frame_graph, VAddr view, u8* packet);

/// Writes MotionBlur's constants into the packet.
void WriteMotionBlur(VAddr frame_graph, VAddr view, u8* packet);

/// Writes the frame's camera into the packet.
void WriteCamera(VAddr view, u8* packet);

/// The fog's values for the header: its flags, the counts of map changes and the noise volumes.
struct FogHeader {
    u32 flags;
    std::array<u32, 2> maps;
    std::array<u32, 2> darkness;
    std::array<u64, 2> noise;
};

/// The values the game's FogCloud, FogDist, FogCast and FogRender passes set up on the draw thread,
/// from the view and the frame graph.
FogHeader WriteFog(VAddr frame_graph, VAddr view, u8* packet);

} // namespace Gr2Port::Capture
