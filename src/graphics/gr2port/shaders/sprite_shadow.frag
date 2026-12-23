// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel program 0x1bfd4ac, a GPU particle's sprite in the shadow pass: the
// combiner's colour alone, with map 3 read nearest and clamped, its alpha times the particle's, and
// the curve with no depth fade; it discards alpha below 2^-23 only after c_materialAttr2.w.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_COMBINER_NEAREST_MAP3
#include "particle_gpu_push.glsl"
#include "particle_combiner.glsl"

// sprite_plain.frag's inputs without the distance; of the colour only the alpha is read.
layout(location = 0) in vec4 attr0;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 4) in vec4 attr4;
layout(location = 5) in vec4 attr5;
layout(location = 10) flat in vec4 attr10;
layout(location = 0) out vec4 color0;

void main() {
    ParticleDraw draw = Draw();
    const vec4 combined = CombinedMaps(draw, floatBitsToUint(attr10.y), attr2.xy, attr3.xy,
                                       attr4.xy, attr5.xy);
    if (uintBitsToFloat(0x34000000u) > combined.a) {
        discard;
    }
    const vec4 curved = UnfadedCurved(draw, combined.rgb, attr0.a * combined.a, attr2.zw, attr3.z,
                                      floatBitsToUint(attr10.x));
    if (uintBitsToFloat(0x34000000u) > curved.a) {
        discard;
    }
    color0 = Premultiplied(draw, curved.rgb, curved.a);
}
