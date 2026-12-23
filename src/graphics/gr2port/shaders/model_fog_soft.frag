// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel program 0x1bde678, a GPU particle's model in the fog passes: as
// sprite_fog_soft.frag, with the alpha faded by the angle the model's normal makes with the
// view, as model_distortion_soft.frag.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_COMBINER_EDGE
#define PARTICLE_PUSH_LIGHTS
#include "particle_gpu_push.glsl"
#include "particle_combiner.glsl"
#include "particle_gpu_material.glsl"
#include "particle_gpu_model.glsl"
#include "particle_fog.glsl"
#include "particle_gpu_fog.glsl"

// The particle's colour and alpha; its distance in x and the scale of its dissolve's place in w;
// map 0's texture coordinates in x and y, and a vector whose length can pick the place on its curve
// in z and w; map 1's coordinates, and a value in thousandths that can pick it in z; map 2's
// coordinates; map 3's coordinates; the view normal, and the place on the material's curves in w;
// the particle's position for the fog; the particle's curve, material set and material, as bits.
layout(location = 0) in vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 4) in vec4 attr4;
layout(location = 5) in vec4 attr5;
layout(location = 6) in vec4 attr6;
layout(location = 8) in vec4 attr8;
layout(location = 10) flat in vec4 attr10;
layout(location = 0) out vec4 color0;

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
    const float particle_alpha =
        Eroded(draw, material, curve_offset, attr6.w, attr0.a * combined.a, attr2.xy, attr1.w,
               attr1.x, threshold.x);
    if (uintBitsToFloat(0x34000000u) > particle_alpha) {
        discard;
    }
    const float edge_fade = EdgeFade(material, curve_offset, attr6.w, attr6.z);
    if (uintBitsToFloat(0x34000000u) > edge_fade) {
        discard;
    }
    const vec2 place = vec2(position.x * (1.0 / draw.constants[ScreenSize]),
                            position.y * (1.0 / draw.constants[ScreenSize + 1u]));
    const float fade = clamp(DepthDistance(draw, place, attr1.x) * fade_scale, 0.0, 1.0);
    const vec4 curved = MaterialCurved(draw, attr0.rgb * combined.rgb, edge_fade * particle_alpha,
                                       fade, threshold, attr2.zw, attr3.z, curve_offset);
    color0 = Premultiplied(
        draw, MaterialFogged(material, curve_offset, attr6.w, curved.rgb, place, attr8.xyz),
        curved.a);
}
