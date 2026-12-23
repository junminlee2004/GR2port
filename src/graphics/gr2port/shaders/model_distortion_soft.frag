// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel program 0x1beadf8, a GPU particle's distortion model: as
// model_distortion.frag, with the material's dissolve, edge fade and depth fade.
#version 460
#extension GL_GOOGLE_include_directive : require

#include "particle_gpu_push.glsl"
#include "particle_frame.glsl"
#include "particle_gpu_material.glsl"
#include "particle_gpu_model.glsl"

// The strengths of red, green and blue, and alpha; distance in x, the dissolve's scale in w; the
// map's coordinates in x and y, the curve's vector in z and w; the curve's value in z; normal, and
// the place on the material's curves in w; tangent; curve, material set and material, as bits.
layout(location = 0) in vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 6) in vec4 attr6;
layout(location = 7) in vec4 attr7;
layout(location = 10) flat in vec4 attr10;
layout(location = 0) out vec4 color0;

void main() {
    ParticleDraw draw = Draw();
    const vec2 position = GamePosition(draw);
    const uint material = GpuMaterial(draw, floatBitsToUint(attr10.y), floatBitsToUint(attr10.z));
    const uint curve_offset = floatBitsToUint(attr10.x);
    const vec2 inverse_size =
        vec2(1.0 / draw.constants[ScreenSize], 1.0 / draw.constants[ScreenSize + 1u]);
    const vec3 color = FrameScene(position, DistortionMap(draw, attr2.xy), attr6.xyz, attr7.xyz,
                                  attr0.xyz, inverse_size);

    const float fade_scale = FadeScale(draw, material, curve_offset, attr6.w);
    const vec2 threshold = DissolveThreshold(material, curve_offset, attr6.w);
    const float particle_alpha = ErodedAlpha(draw, material, curve_offset, attr6.w, attr0.w,
                                             attr2.xy, attr1.w, attr1.x, threshold.x);
    if (uintBitsToFloat(0x34000000u) > particle_alpha) {
        discard;
    }
    const float edge_fade = EdgeFade(material, curve_offset, attr6.w, attr6.z);
    if (uintBitsToFloat(0x34000000u) > edge_fade) {
        discard;
    }
    const float fade =
        clamp(DepthDistance(draw, position * inverse_size, attr1.x) * fade_scale, 0.0, 1.0);
    color0 = MaterialColor(draw, color, edge_fade * particle_alpha, fade, threshold, attr2.zw,
                           attr3.z, curve_offset);
}
