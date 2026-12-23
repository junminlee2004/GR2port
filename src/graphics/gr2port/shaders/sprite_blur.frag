// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel program 0x1bcb678, a blur sprite: the scene's colour behind the
// particle, faded by the depth behind it and coloured by its curve, times its alpha.
#version 460
#extension GL_GOOGLE_include_directive : require

#include "particle_pixel.glsl"

// The particle's alpha in location 0's w, its distance in location 1's x, a vector whose length can
// pick the place on its curve in location 2's z and w, a value in thousandths that can pick it in
// location 3's z, and its curve in location 10's x, as bits.
layout(location = 0) in vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 10) flat in vec4 attr10;
layout(location = 0) out vec4 color0;

void main() {
    ParticleDraw draw = Draw();
    const vec2 position = GamePosition(draw);
    const vec2 place = vec2(position.x * (1.0 / draw.constants[ScreenSize]),
                            position.y * (1.0 / draw.constants[ScreenSize + 1u]));
    const vec3 background =
        textureLod(sampler2D(background_texture, curve_sampler), BackgroundCoord(place), 0.0).rgb;
    // The game's program adds the one sample ten times and takes a tenth.
    vec3 sum = vec3(0.0);
    for (uint tap = 0u; tap < 10u; tap++) {
        sum = background + sum;
    }
    const float fade = DepthFade(draw, place, attr1.x);
    color0 = SceneColor(draw, 0.1 * sum, attr0.w, fade, vec2(attr2.z, attr2.w), attr3.z,
                        floatBitsToUint(attr10.x));
}
