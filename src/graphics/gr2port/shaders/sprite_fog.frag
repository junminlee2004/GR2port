// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel programs 0x1bc252c, a sprite in the fog passes, and 0x1bdcae8, a
// model: as sprite_plain.frag, with the colour through the fog before it is premultiplied.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_PUSH_LIGHTS
#include "particle_gpu_push.glsl"
#include "particle_combiner.glsl"
#include "particle_fog.glsl"

// sprite_plain.frag's inputs, with the particle's position for the fog before the curve.
layout(location = 0) in vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 4) in vec4 attr4;
layout(location = 5) in vec4 attr5;
layout(location = 8) in vec4 attr8;
layout(location = 10) flat in vec4 attr10;
layout(location = 0) out vec4 color0;

void main() {
    ParticleDraw draw = Draw();
    const vec2 position = GamePosition(draw);
    const vec4 combined = CombinedMaps(draw, floatBitsToUint(attr10.y), attr2.xy, attr3.xy,
                                       attr4.xy, attr5.xy);
    if (uintBitsToFloat(0x34000000u) > combined.a) {
        discard;
    }
    const vec2 place = vec2(position.x * (1.0 / draw.constants[ScreenSize]),
                            position.y * (1.0 / draw.constants[ScreenSize + 1u]));
    const float fade = DepthFade(draw, place, attr1.x);
    const vec4 curved = CurvedColor(draw, attr0.rgb * combined.rgb, attr0.a * combined.a, fade,
                                    attr2.zw, attr3.z, floatBitsToUint(attr10.x));
    color0 = Premultiplied(draw, Fogged(curved.rgb, place, attr8.xyz), curved.a);
}
