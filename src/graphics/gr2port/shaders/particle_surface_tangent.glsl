// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the game's mesh particle surface programs with a tangent share beside particle_surface.glsl:
// the parallax through the heights in the normal map's alpha, and the normal map in the tangent
// frame.

#include "particle_surface.glsl"

// u_fParallax: how far the view moves the normal map's place at height 0.
const uint Parallax = 33u;

// The game's conversion to an integer: NaN gives 0, other values are clamped to the int range.
int GameInt(float value) {
    return isnan(value) ? 0 : int(clamp(value, -2147483648.0, 2147483520.0));
}

// The normal map's place where the view meets the heights in its alpha, 1 where its handle is 0.
// From height 1 down, in 14 - 6 z steps for the unit normal's z, the place moves against `view`
// until a height rises above the step's. The meeting height is interpolated between the last two
// steps, and the place moves by `view` times 1 less that height.
vec2 ParallaxPlace(ParticleMaterial material, vec2 place, vec2 view, float normal_z) {
    // The gradients the game's program takes: the place plus its difference across the quad, less
    // the place.
    const vec2 dx = (place + dFdxCoarse(place)) - place;
    const vec2 dy = (place + dFdyCoarse(place)) - place;
    // A broken normal's z still takes at most the 20 steps of -1.
    const int steps = clamp(GameInt(-6.0 * normal_z + 14.0), 0, 20);
    const float step = 1.0 / float(steps);
    const vec2 step_offset = step * view;
    const uint handle = material.maps[NormalMap];
    vec2 at = place;
    float depth = 1.0;
    float height = 0.0;
    float above = 1.0;
    for (int i = 0; i < steps; i++) {
        at -= step_offset;
        height = handle == 0u
                     ? 1.0
                     : textureGrad(sampler2D(textures[nonuniformEXT(handle & TextureSlotMask)],
                                             texture_sampler),
                                   at, dx, dy)
                           .a;
        depth -= step;
        if (height > depth) {
            break;
        }
        above = height;
    }
    const float above_depth = step + depth;
    const float before = above_depth - above;
    const float after = depth - height;
    float meet = 0.0;
    if (before != after) {
        const float lower = depth * before;
        meet = (above_depth * -after + lower) * (1.0 / (before - after));
    }
    return view * -(1.0 - meet) + place;
}

// HalfOverlay with its difference in one fused step, for the channels where the game's programs
// take it so.
float FusedHalfOverlay(float factor, float other, float layer) {
    const float base = factor * other;
    return 0.5 * fma(factor, -other, Overlay(base, layer)) + base;
}

// The normal map's normal turned by the tangent frame: the unit tangent, the bitangent (the unit
// normal across the unit tangent, times the sign of the tangent's w) and the unit normal.
vec3 FrameNormal(vec3 map_normal, vec4 tangent, vec3 normal) {
    const vec3 unit_tangent = Normalized(tangent.xyz);
    const float handedness = float(int(0.0 < tangent.w) - int(0.0 > tangent.w));
    const vec3 bitangent = vec3(unit_tangent.y * -normal.z + normal.y * unit_tangent.z,
                                unit_tangent.z * -normal.x + normal.z * unit_tangent.x,
                                unit_tangent.x * -normal.y + normal.x * unit_tangent.y) *
                           handedness;
    return map_normal.z * normal + (map_normal.y * bitangent + map_normal.x * unit_tangent);
}
