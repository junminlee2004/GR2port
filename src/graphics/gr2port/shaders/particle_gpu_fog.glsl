// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The fog of the game's GPU particle pixel programs for the fog passes, scaled by the particle's
// material. Include particle_gpu_material.glsl and particle_fog.glsl first.

// The colour through the fog as Fogged, with the material's scales of the fog at x
// (CurvedFogScale): of the volumetric fog's texture, of the fog's colour and of its strength.
vec3 MaterialFogged(uint material, uint curve_offset, float x, vec3 color, vec2 place,
                    vec3 position) {
#ifdef PARTICLE_FLAT_MATERIAL
    const vec3 scale = flat_fog_fade.xyz;
#else
    const vec3 scale = CurvedFogScale(material, curve_offset, x);
#endif
    FogConstants fog = FogConstants(fog_address);
    const vec4 volume = FogThrough(place, position);
    const float through = volume.a;
    const vec3 kept = fma(vec3(scale.x), volume.rgb, color * through);
    const float cover = (fog.words[7] * scale.z) *
                        clamp(uintBitsToFloat(0xbf317218u) * log2(through), 0.0, 1.0);
    const vec3 fog_color = vec3(fog.words[4], fog.words[5], fog.words[6]);
    return fma(fma(fog_color, vec3(scale.y), -kept), vec3(cover), kept);
}
