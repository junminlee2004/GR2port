// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The pixels of enemy_motion.vert's draws: their motion since the last frame, or with ENEMY_WARP
// their colour in Motion Warp's frame, as character_depth.frag gives the Character list's.
#version 460
#extension GL_GOOGLE_include_directive : require

#include "scene.glsl"
#ifdef ENEMY_WARP
#define MOTION_WARP
#endif
#include "motion_pixel.glsl"

#ifdef ENEMY_WARP
// After enemy_vertex.glsl's push constants: the size of the frame's world, which Dynamic
// Resolution draws into the top left of the scene's images.
layout(push_constant) uniform Push {
    layout(offset = 36) float frame_width;
    float frame_height;
};
#endif

void main() {
#ifdef ENEMY_WARP
    WriteShown(vec2(frame_width, frame_height));
#else
    WriteMotion(1.0);
#endif
}
