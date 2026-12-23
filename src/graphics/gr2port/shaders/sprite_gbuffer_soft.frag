// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel program 0x1bd2cdc, a GPU particle's sprite in the G-buffer pass: as
// sprite_plain_soft.frag, with the particle's normal packed into the second target and fixed
// values in the third, as sprite_gbuffer.frag. With MODEL 0x1bf6380, a GPU particle's model, as
// sprite_plain_soft.frag's.
#version 460
#extension GL_GOOGLE_include_directive : require

#include "particle_gpu_push.glsl"
#include "particle_combiner.glsl"
#include "particle_gpu_material.glsl"
#ifdef MODEL
#define PARTICLE_COMBINER_EDGE
#include "particle_gpu_model.glsl"
#endif

// sprite_plain_soft.frag's inputs, with the particle's normal beside the place on the curves.
layout(location = 0) in vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 4) in vec4 attr4;
layout(location = 5) in vec4 attr5;
layout(location = 6) in vec4 attr6;
layout(location = 10) flat in vec4 attr10;
layout(location = 0) out vec4 color0;
layout(location = 1) out vec4 color1;
layout(location = 2) out vec4 color2;

void main() {
    ParticleDraw draw = Draw();
    const vec2 position = GamePosition(draw);
    const uint set = floatBitsToUint(attr10.y);
    const uint material = GpuMaterial(draw, set, floatBitsToUint(attr10.z));
    const vec4 combined = CombinedMaps(draw, set, attr2.xy, attr3.xy, attr4.xy, attr5.xy);
    if (uintBitsToFloat(0x34000000u) > combined.a) {
        discard;
    }
    const uint curve_offset = floatBitsToUint(attr10.x);
    const float fade_scale = FadeScale(draw, material, curve_offset, attr6.w);
    const vec2 threshold = DissolveThreshold(material, curve_offset, attr6.w);
    float particle_alpha =
        Eroded(draw, material, curve_offset, attr6.w, attr0.a * combined.a, attr2.xy, attr1.w,
               attr1.x, threshold.x);
    if (uintBitsToFloat(0x34000000u) > particle_alpha) {
        discard;
    }
#ifdef MODEL
    const float edge_fade = EdgeFade(material, curve_offset, attr6.w, attr6.z);
    if (uintBitsToFloat(0x34000000u) > edge_fade) {
        discard;
    }
    particle_alpha = edge_fade * particle_alpha;
#endif
    const vec2 place = vec2(position.x * (1.0 / draw.constants[ScreenSize]),
                            position.y * (1.0 / draw.constants[ScreenSize + 1u]));
    const float fade = clamp(DepthDistance(draw, place, attr1.x) * fade_scale, 0.0, 1.0);
    color0 = MaterialColor(draw, attr0.rgb * combined.rgb, particle_alpha, fade, threshold,
                           attr2.zw, attr3.z, curve_offset);
    color1 = vec4(unpackHalf2x16(packHalf2x16(GBufferNormal(attr6.xyz))), 0.0, 0.0);
    // 1, 1, 1 and 0.1 as a half.
    color2 = vec4(1.0, 1.0, 1.0, 0.0999755859375);
}
