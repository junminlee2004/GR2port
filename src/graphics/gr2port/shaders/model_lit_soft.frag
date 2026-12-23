// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel program 0x1bfa528, a GPU particle's lit model: as model_lit.frag, with
// the lights' luma shifted by the material, the soft steps of sprite_plain_soft.frag and the
// edge fade of model_distortion_soft.frag. With PARTICLE_FOG 0x1be2fc8, as
// sprite_plain_soft.frag's.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_COMBINER_EDGE
#define PARTICLE_PUSH_LIGHTS
#include "particle_gpu_push.glsl"
#include "particle_combiner.glsl"
#include "particle_gpu_material.glsl"
#include "particle_gpu_model.glsl"
#include "particle_lit.glsl"
#include "particle_gpu_lit.glsl"
#ifdef PARTICLE_FOG
#include "particle_fog.glsl"
#include "particle_gpu_fog.glsl"
#endif

// Colour and alpha; distance in x, the dissolve's scale in w; map 0's coordinates, then a vector
// for the curve; map 1's, then a value for it in z; map 2's; map 3's; view normal, place on the
// curves in w; view tangent and its sign; view position; curve, material set and material, as bits.
layout(location = 0) in vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 4) in vec4 attr4;
layout(location = 5) in vec4 attr5;
layout(location = 6) in vec4 attr6;
layout(location = 7) in vec4 attr7;
layout(location = 8) in vec4 attr8;
layout(location = 10) flat in vec4 attr10;
layout(location = 0) out vec4 color0;

void main() {
    ParticleDraw draw = Draw();
    const vec2 position = GamePosition(draw);
    const uint set = floatBitsToUint(attr10.y);
    const uint material = GpuMaterial(draw, set, floatBitsToUint(attr10.z));
    const Layers layers = CombinerLayers(draw, set, attr2.xy, attr3.xy, attr4.xy, attr5.xy);
    const vec4 combined = Combined(draw, layers);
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
    // The view normal, or where c_gpufxUsed.x's bit 21 picks a layer (below 7), the layer from -1
    // to 1 through the tangent frame, negated.
    const vec3 normal = attr6.xyz;
    vec3 surface = normal;
    const uint normal_layer = bitfieldExtract(draw.gpufx_used[0], 21, 3);
    if (normal_layer < 7u) {
        const vec3 map = 2.0 * LayerAt(layers, normal_layer).color.rgb + -1.0;
        const vec3 tangent = attr7.xyz;
        const vec3 bitangent = vec3(tangent.y * -normal.z + normal.y * tangent.z,
                                    tangent.z * -normal.x + normal.z * tangent.x,
                                    tangent.x * -normal.y + normal.x * tangent.y) *
                               Handedness(attr7.w);
        surface = -(map.z * normal + (map.y * bitangent + tangent * map.x));
    }
    const vec3 n =
        (1.0 / sqrt(surface.z * surface.z + (surface.y * surface.y + surface.x * surface.x))) *
        surface;

    LightConstants light = LightConstants(light_address);
    const float n_dot_l = light.words[6] * n.z + (light.words[5] * n.y + light.words[4] * n.x);
    const vec2 shift = LightShift(material, curve_offset, attr6.w);
    const vec2 place = vec2(position.x * (1.0 / draw.constants[ScreenSize]),
                            position.y * (1.0 / draw.constants[ScreenSize + 1u]));
    const vec3 lit = ModelPointLights(light, LightCellFirst(light, place), attr8.xyz, n,
                                      DirectionalDiffuse(light, -n_dot_l, shift), shift);
    const float fade = clamp(DepthDistance(draw, place, attr1.x) * fade_scale, 0.0, 1.0);
    const vec3 color = (attr0.rgb * combined.rgb) * lit;
#ifdef PARTICLE_FOG
    const vec4 curved = MaterialCurved(draw, color, edge_fade * particle_alpha, fade, threshold,
                                       attr2.zw, attr3.z, curve_offset);
    color0 = Premultiplied(
        draw, MaterialFogged(material, curve_offset, attr6.w, curved.rgb, place, attr8.xyz),
        curved.a);
#else
    color0 = MaterialColor(draw, color, edge_fade * particle_alpha, fade, threshold, attr2.zw,
                           attr3.z, curve_offset);
#endif
}
