// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require

// particle_half's passes: a quad over the part of the target that the draws of some areas may land
// in, as particle_view.comp marks it, or over all of the target. The passes write nothing where no
// draw landed.

#include "address.glsl"

// As particles.cpp's HalfPush: the pass and the last texel are particle_half.frag's; the areas, a
// bit each, the target's size, and how far the areas reach, null for all of the target.
layout(push_constant) uniform Constants {
    uint pass;
    uint areas;
    ivec2 last;
    ivec2 size;
    Address reach_address;
};

// Per area, from the frame's right side, its bottom, its left and its top, each in 65536ths of the
// frame and 1 more, or 0 where nothing lands.
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Areas {
    uvec4 reach[3];
};

// The pixels around a draw's own that its passes touch: a half pixel is two pixels, the composite
// filters it over the two next to them, and a draw covers up to one more by its jitter.
const float Margin = 6.0;

void main() {
    vec2 from = vec2(0.0);
    vec2 to = vec2(size);
    if (!IsNull(reach_address)) {
        uvec4 reach = uvec4(0u);
        for (uint area = 0u; area < 3u; area++) {
            if ((areas >> area & 1u) != 0u) {
                reach = max(reach, Areas(reach_address).reach[area]);
            }
        }
        if (reach.x == 0u) {
            to = from;
        } else {
            const vec4 sides = vec4(reach - 1u) / 65536.0;
            from = max(floor(vec2(size) * (1.0 - sides.xy)) - Margin, from);
            to = min(ceil(vec2(size) * sides.zw) + Margin, to);
        }
    }
    const vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    gl_Position = vec4(2.0 * mix(from, to, corner) / vec2(size) - 1.0, 0.0, 1.0);
}
