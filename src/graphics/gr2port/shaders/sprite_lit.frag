// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel program 0x1bd4e5c, a lit sprite: as sprite_plain.frag, with the
// colour lit by the directional light and the point lights for the sprite's normal, a picked
// layer's (or the vertex's) turned by the particle's angle. With PARTICLE_FOG 0x1bc6614, as
// sprite_plain.frag's.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_PUSH_LIGHTS
#include "particle_gpu_push.glsl"
#include "particle_combiner.glsl"
#include "particle_lit.glsl"
#ifdef PARTICLE_FOG
#include "particle_fog.glsl"
#endif

// sprite_plain.frag's inputs, with the particle's angle beside the distance, in y, the normal's x
// and y, where no layer gives it, in the vector, and the view position before the curve.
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
    const Layers layers = CombinerLayers(draw, floatBitsToUint(attr10.y), attr2.xy, attr3.xy,
                                         attr4.xy, attr5.xy);
    const vec4 combined = Combined(draw, layers);
    if (uintBitsToFloat(0x34000000u) > combined.a) {
        discard;
    }
    // The normal's x and y from -1 to 1 and its blue from the layer c_gpufxUsed.x's bit 21 picks
    // (7 for the vertex's z and w and no blue), turned by the angle; its z is 1 less the blue's
    // and the turned x and y's squares.
    vec3 map = vec3(attr2.zw, 0.0);
    const uint normal_layer = bitfieldExtract(draw.gpufx_used[0], 21, 3);
    if (normal_layer < 7u) {
        const vec4 normal_map = LayerAt(layers, normal_layer).color;
        map = vec3(2.0 * normal_map.rg + -1.0, normal_map.b);
    }
    const float angle = attr1.y;
    const float cosine = sin(
        6.283185307 *
        fract(fma(angle, uintBitsToFloat(0x3e22f983u), uintBitsToFloat(0x3e7ffe10u))));
    const float sine = sin(6.283185307 * fract(uintBitsToFloat(0x3e22f983u) * angle));
    const float x = fma(map.x, cosine, sine * -map.y);
    const float y = fma(cosine, map.y, map.x * sine);
    const float xy = fma(y, y, x * x);
    const float z = 1.0 - fma(map.z, map.z, xy);
    const float inverse = 1.0 / sqrt(fma(z, z, xy));
    const vec3 n = vec3(-x * inverse, inverse * y, inverse * z);

    LightConstants light = LightConstants(light_address);
    const float n_dot_l = light.words[6] * n.z + (light.words[5] * n.y + light.words[4] * n.x);
    const vec2 place = vec2(position.x * (1.0 / draw.constants[ScreenSize]),
                            position.y * (1.0 / draw.constants[ScreenSize + 1u]));
    // c_projMat's first three rows turn the point lights' directions into the sprite's frame.
    const vec3 lit = SpritePointLights(
        light, LightCellFirst(light, place), attr8.xyz, n,
        vec3(draw.constants[16], draw.constants[17], draw.constants[18]),
        vec3(draw.constants[20], draw.constants[21], draw.constants[22]),
        vec3(draw.constants[24], draw.constants[25], draw.constants[26]),
        DirectionalDiffuse(light, n_dot_l, NoLightShift), NoLightShift);
    const float fade = DepthFade(draw, place, attr1.x);
    const vec4 curved = CurvedColor(draw, (attr0.rgb * combined.rgb) * lit, attr0.a * combined.a,
                                    fade, attr2.zw, attr3.z, floatBitsToUint(attr10.x));
#ifdef PARTICLE_FOG
    const vec3 color = Fogged(curved.rgb, place, attr8.xyz);
#else
    const vec3 color = curved.rgb;
#endif
    color0 = Premultiplied(draw, color, curved.a);
}
