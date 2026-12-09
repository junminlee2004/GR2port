// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Motion Warp's sprites that move with their emitter (sprite_motion.vert): the core of the sprite
// holds its centre's motion and its reversed depth, which frame_generation_near.comp takes where
// it is nearer than the scene. The sprite's glow beyond the core keeps the scene's motion.
#version 460

layout(location = 11) flat in vec2 moved;
layout(location = 12) in vec2 side;

layout(location = 0) out vec4 motion;

// The core's radius, a share of the sprite's half size.
const float Core = 0.5;

void main() {
    if (dot(side, side) > Core * Core) {
        discard;
    }
    motion = vec4(moved, gl_FragCoord.z, 1.0);
}
