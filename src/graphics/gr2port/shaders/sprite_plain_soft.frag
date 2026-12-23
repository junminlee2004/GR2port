// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel program 0x1bcd4a4, a GPU particle's sprite: as sprite_plain.frag, with
// the alpha dissolved by the material's noise and held to the dissolve's threshold after
// c_materialAttr2.w, and the depth fade scaled by the material. With PARTICLE_FOG 0x1bc40bc, the
// fog passes': the colour goes through the fog, scaled by the material, before it is premultiplied.
// With MODEL 0x1be8198, and 0x1bde678 in the fog passes, a GPU particle's model, whose alpha also
// fades by the angle its normal makes with the view.
#version 460
#extension GL_GOOGLE_include_directive : require

#ifdef PARTICLE_FOG
#define PARTICLE_PUSH_LIGHTS
#endif
#include "particle_gpu_push.glsl"
#include "particle_combiner.glsl"
#include "particle_gpu_material.glsl"
#ifdef MODEL
#define PARTICLE_COMBINER_EDGE
#include "particle_gpu_model.glsl"
#endif
#ifdef PARTICLE_FOG
#include "particle_fog.glsl"
#include "particle_gpu_fog.glsl"
#endif

// sprite_plain.frag's inputs, with the scale of the dissolve's place beside the distance, in w; a
// model's view normal, and the place on the material's curves in w; the particle's curve, material
// set and material, as bits.
layout(location = 0) in vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 4) in vec4 attr4;
layout(location = 5) in vec4 attr5;
layout(location = 6) in vec4 attr6;
#ifdef PARTICLE_FOG
// The particle's position for the fog.
layout(location = 8) in vec4 attr8;
#endif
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
    const vec3 color = attr0.rgb * combined.rgb;
#ifdef PARTICLE_FOG
    const vec4 curved = MaterialCurved(draw, color, particle_alpha, fade, threshold,
                                       attr2.zw, attr3.z, curve_offset);
    color0 = Premultiplied(
        draw, MaterialFogged(material, curve_offset, attr6.w, curved.rgb, place, attr8.xyz),
        curved.a);
#else
    color0 = MaterialColor(draw, color, particle_alpha, fade, threshold, attr2.zw,
                           attr3.z, curve_offset);
#endif
}
