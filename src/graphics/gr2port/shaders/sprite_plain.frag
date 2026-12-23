// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel programs 0x1bc0d3c, a sprite, and 0x1bedeb0, a model: the four maps
// mixed by the combiner, times the particle's colour and alpha, faded by the depth behind it and
// coloured by its curve. With PARTICLE_FOG 0x1bc252c and 0x1bdcae8, those of the fog passes: the
// colour goes through the fog before it is premultiplied.
#version 460
#extension GL_GOOGLE_include_directive : require

#ifdef PARTICLE_FOG
#define PARTICLE_PUSH_LIGHTS
#endif
#include "particle_gpu_push.glsl"
#include "particle_combiner.glsl"
#ifdef PARTICLE_FOG
#include "particle_fog.glsl"
#endif

// The particle's colour; its distance in x; map 0's place, and a vector whose length can pick the
// place on the curve in z and w; map 1's place, and a value in thousandths that can pick it in z;
// maps 2 and 3's places; the particle's curve and material, as bits.
layout(location = 0) in vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 4) in vec4 attr4;
layout(location = 5) in vec4 attr5;
#ifdef PARTICLE_FOG
// The particle's position for the fog.
layout(location = 8) in vec4 attr8;
#endif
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
#ifdef PARTICLE_FOG
    const vec3 color = Fogged(curved.rgb, place, attr8.xyz);
#else
    const vec3 color = curved.rgb;
#endif
    color0 = Premultiplied(draw, color, curved.a);
}
