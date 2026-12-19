// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require

#include "scene.glsl"

layout(set = 0, binding = 0) uniform sampler2D source;
layout(set = 0, binding = 1) uniform sampler2D last_bloom;
// For Motion Warp, which moves the bloom of the Character list and the enemies with them
// (Look::ListBloomView), the blur keeps what they change of the bloom apart: its sum less the
// world's own without them, by the width of the world's depth. A source texel with a negative
// alpha tells that list_source differs there, its depth term the alpha's size.
#ifdef LIST_ACROSS
// The bright pass of the world behind them, its depth term in alpha (bloom_extract.frag).
layout(set = 0, binding = 2) uniform sampler2D list_source;
#endif
#ifdef LIST_DOWN
// The first blur's change, the world's depth term in alpha, and the last frame's.
layout(set = 0, binding = 2) uniform sampler2D list_source;
layout(set = 0, binding = 3) uniform sampler2D last_list_bloom;
#endif

layout(push_constant) uniform Constants {
    Grade grade;
    // One texel of the source along the blur's direction.
    vec2 step_size;
    // 1 when the last frame's bloom blends in, and with LIST_DOWN 2 more when the last frame's
    // change does.
    uint feedback;
};

layout(location = 0) in vec2 position;

layout(location = 0) out vec4 color;
#if defined(LIST_ACROSS) || defined(LIST_DOWN)
layout(location = 1) out vec4 list_color;
#endif

// The game's weight table has 16 rows of 16 Gaussian weights, row j of variance 1.875 (j + 1),
// each row scaled so that its 32 taps sum to 1.
const uint Weights = 16u;
const float VariancePerRow = 1.875;
// The last frame's bloom fades by this much each frame.
const float FeedbackFade = 1.0 / 255.0;
#if defined(LIST_ACROSS) || defined(LIST_DOWN)
// The least size of a negative alpha, which keeps the sign of a depth term of 0.
const float ListLeast = 1.0 / 16384.0;
#endif

// The sum of the 32 taps of the table's row before its scaling.
float RowSum(uint row) {
    const float variance = VariancePerRow * float(row + 1u);
    float sum = 0.0;
    for (uint i = 0u; i < Weights; i++) {
        sum += 2.0 * exp(-float(i * i) / (2.0 * variance));
    }
    return sum;
}

// Weight i of the table's row, whose RowSum is sum. Each tap takes its weights where it reads: the
// rows held whole took 16 registers more, and fewer pixels ran at once.
float RowWeight(uint row, uint i, float sum) {
    const float variance = VariancePerRow * float(row + 1u);
    return exp(-float(i * i) / (2.0 * variance)) / sum;
}

// The table's row for depth_term as the game's bilinear sample picks it, between texel centres.
float RowOf(float depth_term) {
    const float t = clamp((depth_term - grade.bloom_width.x) /
                              (grade.bloom_width.y - grade.bloom_width.x),
                          0.0, 1.0);
    return clamp(t * t * (3.0 - 2.0 * t) * float(Weights) - 0.5, 0.0, 15.0);
}

// The game's bloom blur (PS 0x1bb84d0, and 0x1bb8d3c with the last frame): 32 taps along one axis,
// half a texel off centre, with a width picked by the depth term in alpha.
void main() {
    const vec2 uv = 0.5 * position + 0.5;
    const vec4 center = texture(source, uv);
#if defined(LIST_ACROSS) || defined(LIST_DOWN)
    const float depth_term = abs(center.a);
#else
    const float depth_term = center.a;
#endif
    const float row = RowOf(depth_term);
    const uint row0 = uint(row);
    const uint row1 = min(row0 + 1u, Weights - 1u);
    const float sum0 = RowSum(row0);
    const float sum1 = RowSum(row1);
    const float between = row - float(row0);
    vec3 sum = vec3(0.0);
#if defined(LIST_ACROSS) || defined(LIST_DOWN)
    // The world's depth term at the texel, and its own weights where its row is another: the
    // change is then the sum less the world's by those.
    const float world_term = center.a < 0.0 ? texture(list_source, uv).a : depth_term;
    const float world_row = RowOf(world_term);
    const bool rows = world_row != row;
    const uint world_row0 = uint(world_row);
    const uint world_row1 = min(world_row0 + 1u, Weights - 1u);
    float world_sum0 = 0.0;
    float world_sum1 = 0.0;
    if (rows) {
        world_sum0 = RowSum(world_row0);
        world_sum1 = RowSum(world_row1);
    }
    const float world_between = world_row - floor(world_row);
    vec3 list_sum = vec3(0.0);
    bool changed = rows;
    for (uint i = 0u; i < Weights; i++) {
        const vec2 before_uv = uv - float(i) * step_size;
        const vec2 after_uv = uv + float(i + 1u) * step_size;
        const vec4 before = i == 0u ? center : texture(source, before_uv);
        const vec4 after = texture(source, after_uv);
        const vec3 pair = before.rgb + after.rgb;
        const float weight =
            mix(RowWeight(row0, i, sum0), RowWeight(row1, i, sum1), between);
        float world_weight = weight;
        if (rows) {
            world_weight = mix(RowWeight(world_row0, i, world_sum0),
                               RowWeight(world_row1, i, world_sum1), world_between);
            list_sum += (weight - world_weight) * pair;
        }
        if (before.a < 0.0) {
#ifdef LIST_ACROSS
            list_sum += world_weight * (before.rgb - texture(list_source, before_uv).rgb);
#else
            list_sum += world_weight * texture(list_source, before_uv).rgb;
#endif
            changed = true;
        }
        if (after.a < 0.0) {
#ifdef LIST_ACROSS
            list_sum += world_weight * (after.rgb - texture(list_source, after_uv).rgb);
#else
            list_sum += world_weight * texture(list_source, after_uv).rgb;
#endif
            changed = true;
        }
        sum += weight * pair;
    }
#else
    for (uint i = 0u; i < Weights; i++) {
        const vec3 pair = (i == 0u ? center.rgb : texture(source, uv - float(i) * step_size).rgb) +
                          texture(source, uv + float(i + 1u) * step_size).rgb;
        sum += mix(RowWeight(row0, i, sum0), RowWeight(row1, i, sum1), between) * pair;
    }
#endif
    if (feedback != 0u) {
        const float keep = grade.bloom_feedback;
        sum = (1.0 - keep) * sum + keep * texture(last_bloom, uv).rgb - FeedbackFade;
#ifdef LIST_DOWN
        // The last frame's bloom holds its own change, and the fade takes of both blooms alike.
        list_sum *= 1.0 - keep;
        if ((feedback & 2u) != 0u) {
            list_sum += keep * texture(last_list_bloom, uv).rgb;
        }
        // The game's bloom images are 10_11_11 FLOAT, which holds nothing under 0: the fade stops
        // there, for the bloom without the list's change as well, and the change is what lies
        // between the two.
        const vec3 world = max(sum - list_sum, vec3(0.0));
        sum = max(sum, vec3(0.0));
        list_sum = sum - world;
#else
        // The game's bloom images are 10_11_11 FLOAT, which holds nothing under 0: the fade stops
        // there.
        sum = max(sum, vec3(0.0));
#endif
    }
    for (int c = 0; c < 3; c++) {
        if (isnan(sum[c]) || isinf(sum[c])) {
            sum[c] = 0.0;
        }
    }
#if defined(LIST_ACROSS) || defined(LIST_DOWN)
    for (int c = 0; c < 3; c++) {
        if (isnan(list_sum[c]) || isinf(list_sum[c])) {
            list_sum[c] = 0.0;
        }
    }
#endif
#ifdef LIST_ACROSS
    // The second blur finds the change where the sign tells one.
    color = vec4(sum, changed ? -max(depth_term, ListLeast) : depth_term);
    list_color = vec4(list_sum, world_term);
#elif defined(LIST_DOWN)
    color = vec4(sum, depth_term);
    list_color = vec4(list_sum, 0.0);
#else
    color = vec4(sum, center.a);
#endif
}
