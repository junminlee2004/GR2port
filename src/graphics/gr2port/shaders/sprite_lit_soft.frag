// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel program 0x1bd6c74, a GPU particle's lit sprite: as sprite_lit.frag,
// with the lights' luma shifted by the material and the soft steps of sprite_plain_soft.frag. With
// PARTICLE_FOG 0x1bc87e4, as sprite_plain_soft.frag's.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_PUSH_LIGHTS
#include "particle_gpu_push.glsl"
#include "particle_combiner.glsl"
#include "particle_gpu_material.glsl"
#include "particle_lit.glsl"
#include "particle_gpu_lit.glsl"
#include "particle_combiner_lit.glsl"
#ifdef PARTICLE_FOG
#include "particle_fog.glsl"
#include "particle_gpu_fog.glsl"
#endif

// sprite_plain_soft.frag's inputs, with the particle's angle beside the distance, in y, the
// normal's x and y, where no layer gives it, in the vector, and the view position before the curve.
layout(location = 0) in F16 vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 4) in vec4 attr4;
layout(location = 5) in vec4 attr5;
layout(location = 6) in vec4 attr6;
layout(location = 8) in vec4 attr8;
layout(location = 10) flat in vec4 attr10;
layout(location = 0) out F16 vec4 color0;

void main() {
    ParticleDraw draw = Draw();
    const vec2 position = GamePosition(draw);
    const uint set = floatBitsToUint(attr10.y);
    const uint material = GpuMaterial(draw, set, floatBitsToUint(attr10.z));
    const Layers layers = CombinerLayers(draw, set, attr2.xy, attr3.xy, attr4.xy, attr5.xy);
    const F16 vec4 combined = Combined(draw, layers);
    DiscardFaint(combined.a);
    const uint curve_offset = floatBitsToUint(attr10.x);
    const float fade_scale = FadeScale(draw, material, curve_offset, attr6.w);
    const vec2 threshold = DissolveThreshold(material, curve_offset, attr6.w);
    const F16 float particle_alpha =
        Eroded(draw, material, curve_offset, attr6.w, attr0.a * combined.a, attr2.xy, attr1.w,
               attr1.x, threshold.x);
    DiscardFaint(particle_alpha);
    const F16 vec3 n = SpriteNormal(draw, layers, attr2.zw, attr1.y);
    const F16 float n_dot_l = DirectionalDot(n);
    const vec2 shift = LightShift(material, curve_offset, attr6.w);
    const vec2 place = FramePlace(draw, position);
    const F16 vec3 lit = SpriteLight(draw, place, attr8.xyz, n, n_dot_l, shift);
    const F16 float fade = clamp(DepthDistance(draw, place, attr1.x) * fade_scale, 0.0, 1.0);
    const F16 vec3 color = (attr0.rgb * combined.rgb) * lit;
#ifdef PARTICLE_FOG
    const F16 vec4 curved = MaterialCurved(draw, color, particle_alpha, fade, threshold,
                                       attr2.zw, attr3.z, curve_offset);
    color0 = Premultiplied(
        draw, MaterialFogged(material, curve_offset, attr6.w, curved.rgb, place, attr8.xyz),
        curved.a);
#else
    color0 = MaterialColor(draw, color, particle_alpha, fade, threshold, attr2.zw,
                           attr3.z, curve_offset);
#endif
}
