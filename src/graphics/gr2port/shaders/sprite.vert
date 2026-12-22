// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle vertex program 0x1b37a5c, a GPU particle's sprite, as
// particle_gpu_sprite_vertex.glsl writes it, with the depth (w - z) / 2. The material variant
// (PARTICLE_MATERIAL_OUTPUTS, for the fog passes) also works out what the pixel programs read from
// the particle's material, once a corner instead of once a pixel: a sprite's place on its curves
// is the same at its four corners.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_PUSH_LIGHTS
#define PARTICLE_LISTS
#include "particle_gpu_push.glsl"
#include "particle_gpu_vertex.glsl"
#include "particle_gpu_model_vertex.glsl"
#include "particle_gpu_surface_vertex.glsl"
#include "particle_gpu_sprite_vertex.glsl"

#ifdef PARTICLE_MATERIAL_OUTPUTS
// The pixel programs' CurveColor: with no spread, SpreadCurve reads the curve's own column.
vec4 CurveColor(uint curve, float x) {
    return SpreadCurve(curve, x, 0.0, 0.0);
}

#include "particle_gpu_material_values.glsl"

// The combiner's strengths and the material's values, as particle_combiner.glsl and
// particle_gpu_material.glsl take them. The dissolve's threshold and the lights' shift go in
// attr7's place, which no sprite pixel program reads.
layout(location = 11) out vec4 moves;
layout(location = 12) out vec2 last_moves;
layout(location = 13) out vec4 erosion;
layout(location = 14) out vec4 fog_fade;

// The values for a shown corner, from what ParticleSpriteVertex wrote: attr10's bits hold the
// particle's curve, its set and its material within the set, attr6.w its place on its curves.
void WriteMaterialValues() {
    moves = vec4(0.0);
    last_moves = vec2(0.0);
    erosion = vec4(0.0);
    fog_fade = vec4(0.0);
    if (attr8.w == 0.0) {
        return;
    }
    const uvec3 bits = floatBitsToUint(attr10.xyz);
    const uint curve_offset = bits.x;
    const float x = attr6.w;
    // The combiner reads the strengths of the set's first material (c_gpufxUsed.w plus the set),
    // the rest come from the material within the set (GpuMaterial).
    const uint first = DrawWords().words[87] + bits.y;
    const uint material = MaterialWord(first, MaterialSetFirst) + bits.z;
    moves = vec4(MaterialFloat(first, 1u), MaterialFloat(first, 2u), MaterialFloat(first, 3u),
                 MaterialFloat(first, 6u));
    last_moves = vec2(MaterialFloat(first, 7u), MaterialFloat(first, 11u));
    erosion = CurvedErosion(material, curve_offset, x);
    // c_materialAttr.y above 0 turns the depth fade's scale on.
    fog_fade = vec4(CurvedFogScale(material, curve_offset, x),
                    DrawFloat(73u) > 0.0 ? CurvedFadeScale(material, curve_offset, x) : 1.0);
    attr7 = vec4(CurvedThreshold(material, curve_offset, x),
                 CurvedLightShift(material, curve_offset, x));
}
#endif

void main() {
    const vec4 clip = ParticleSpriteVertex();
    gl_Position = vec4(clip.x, clip.y, 0.5 * (clip.w - clip.z), clip.w);
#ifdef PARTICLE_MATERIAL_OUTPUTS
    WriteMaterialValues();
#endif
}
