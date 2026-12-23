// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Motion Warp's sprites that move with their emitter (sprite_motion.vert), drawn at the size of its
// nearest surfaces: the sprite's core holds its centre's motion and, in z, its reversed depth, for
// frame_generation_near.comp. The glow around the core keeps the scene's motion. So do sprites that
// let more than half of the scene through and cores narrower than a tile of the nearest surfaces,
// which would drag the scene behind them along.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_PUSH_LIGHTS
#define PARTICLE_PUSH_MOTION
#include "particle_gpu_push.glsl"
#include "particle_combiner.glsl"

// particle_gpu_sprite_vertex.glsl's colour and alpha, maps 0 to 3's texture coordinates and
// material set, as sprite_plain.frag reads them.
layout(location = 0) in vec4 attr0;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 4) in vec4 attr4;
layout(location = 5) in vec4 attr5;
layout(location = 10) flat in vec4 attr10;
layout(location = 11) flat in vec2 moved;
layout(location = 12) in vec2 side;

layout(location = 0) out vec4 surface;

// The core's radius, a share of the sprite's half size.
const float Core = 0.5;
// The least alpha that moves the core's pixel with the sprite.
const float Covering = 0.5;
// The least width of a core that moves with the sprite, in texels of the nearest surfaces.
const float LeastCore = 8.0;

void main() {
    // side goes from -1 to 1 across the sprite, so the core spans 2 Core over its slope texels.
    const vec2 slope = vec2(length(vec2(dFdx(side.x), dFdy(side.x))),
                            length(vec2(dFdx(side.y), dFdy(side.y))));
    if (dot(side, side) > Core * Core || max(slope.x, slope.y) * LeastCore > 2.0 * Core) {
        discard;
    }
    const vec4 combined = CombinedMaps(Draw(), floatBitsToUint(attr10.y), attr2.xy, attr3.xy,
                                       attr4.xy, attr5.xy);
    if (attr0.a * combined.a < Covering) {
        discard;
    }
    surface = vec4(moved, gl_FragCoord.z, 0.0);
}
