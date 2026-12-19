// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Motion Warp's sprites that move with their emitter (sprite_motion.vert), drawn at the size of
// Motion Warp's nearest surfaces: the core of the sprite holds its centre's motion and, in z, its
// reversed depth, which frame_generation_near.comp takes where it is nearer than the scene. The
// sprite's glow beyond the core keeps the scene's motion, and so does the core where the sprite's
// alpha through its maps leaves more than half of the scene behind it showing: the large, faint
// field around Kat as she shifts gravity moved the scene behind it with her. So does a sprite
// whose core is narrower than a tile of the nearest surfaces: a mote of dust that moved by itself
// left a hole of the scene behind it several times its size.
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
layout(location = 10) flat in vec4 attr6;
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
    const vec4 combined = CombinedMaps(Draw(), floatBitsToUint(attr6.y), attr2.xy, attr3.xy,
                                       attr4.xy, attr5.xy);
    if (attr0.a * combined.a < Covering) {
        discard;
    }
    surface = vec4(moved, gl_FragCoord.z, 0.0);
}
