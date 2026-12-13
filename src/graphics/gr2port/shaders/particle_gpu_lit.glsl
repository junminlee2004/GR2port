// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The light of the game's lit GPU particle pixel programs, shifted by the particle's material.
// Include particle_gpu_material.glsl and particle_lit.glsl first.

// The material's shift of the lights at x (see NoLightShift).
vec2 LightShift(uint material, uint curve_offset, float x) {
#ifdef PARTICLE_FLAT_MATERIAL
    return flat_threshold_shift.zw;
#else
    return CurvedLightShift(material, curve_offset, x);
#endif
}
