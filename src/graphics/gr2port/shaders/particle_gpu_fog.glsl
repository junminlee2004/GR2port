// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The fog of the game's GPU particle pixel programs for the fog passes, scaled by the particle's
// material. Include particle_gpu_material.glsl and particle_fog.glsl first.

// Fogged, with the material's scales of the fog at x (CurvedFogScale).
F16 vec3 MaterialFogged(uint material, uint curve_offset, float x, F16 vec3 color, vec2 place,
                         vec3 position) {
#ifdef PARTICLE_FLAT_MATERIAL
    const F16 vec3 scale = flat_fog_fade.xyz;
#else
    const F16 vec3 scale = CurvedFogScale(material, curve_offset, x);
#endif
    FogConstants fog = FogConstants(fog_address);
    const F16 vec4 volume = FogThrough(place, position);
    const F16 float through = volume.a;
    const F16 vec3 kept = fma(vec3(scale.x), volume.rgb, color * through);
    const F16 float cover = (fog.words[7] * scale.z) *
                        clamp(-0.693147182 * log2(through), 0.0, 1.0);
    const F16 vec3 fog_color = vec3(fog.words[4], fog.words[5], fog.words[6]);
    return fma(fma(fog_color, vec3(scale.y), -kept), vec3(cover), kept);
}
