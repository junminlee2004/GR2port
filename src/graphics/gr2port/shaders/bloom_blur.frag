// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require

#include "scene.glsl"

#if defined(LIST_ACROSS) || defined(LIST_DOWN)
#define LIST
#endif

layout(set = 0, binding = 0) uniform sampler2D source;
layout(set = 0, binding = 1) uniform sampler2D last_bloom;
// For Motion Warp, the blur keeps apart what the Character list and the enemies change of the bloom
// (Look::ListBloomView): its sum less the world's own, by the width of the world's depth. A source
// texel's negative alpha, whose size is the depth term, tells that list_source differs there.
#ifdef LIST
// With LIST_ACROSS the bright pass of the world behind them (bloom_extract.frag), with LIST_DOWN
// the first blur's change; the world's depth term in alpha.
layout(set = 0, binding = 2) uniform sampler2D list_source;
#endif
#ifdef LIST_DOWN
// The last frame's change.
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
#ifdef LIST
layout(location = 1) out vec4 list_color;
#endif

// The game's weight table has 16 rows of 16 Gaussian weights, row j of variance 1.875 (j + 1),
// each row scaled so that its 32 taps sum to 1.
const uint Weights = 16u;
const float VariancePerRow = 1.875;
// The last frame's bloom fades by this much each frame.
const float FeedbackFade = 1.0 / 255.0;
#ifdef LIST
// The least size of a negative alpha, which keeps the sign of a depth term of 0.
const float ListLeast = 1.0 / 16384.0;
#endif

// Weight 0 of each row.
const float FirstWeights[Weights] = float[Weights](
    0.225614353, 0.170821478, 0.143988669, 0.127150688, 0.115274473, 0.106298649, 0.0991968742,
    0.0933920637, 0.0885313981, 0.0843853707, 0.0807972481, 0.0776556538, 0.0748787622,
    0.0724047379, 0.0701857164, 0.068183883);

// The weights between two of the table's rows, tap by tap: each row's weight of the tap, its ratio
// to the next tap's, and the ratio of that ratio to the one after.
struct TapWeights {
    vec2 rows;
    vec2 ratios;
    vec2 falls;
};

TapWeights WeightsAt(float row) {
    const uint first = uint(row);
    const uint second = min(first + 1u, Weights - 1u);
    const float between = row - float(first);
    const vec2 ratios = exp(-0.5 / (VariancePerRow * vec2(float(first + 1u), float(second + 1u))));
    return TapWeights(vec2(1.0 - between, between) *
                          vec2(FirstWeights[first], FirstWeights[second]),
                      ratios, ratios * ratios);
}

void NextTap(inout TapWeights weights) {
    weights.rows *= weights.ratios;
    weights.ratios *= weights.falls;
}

// The table's row for depth_term as the game's bilinear sample picks it, between texel centres.
float RowOf(float depth_term) {
    const float t = clamp((depth_term - grade.bloom_width.x) /
                              (grade.bloom_width.y - grade.bloom_width.x),
                          0.0, 1.0);
    return clamp(t * t * (3.0 - 2.0 * t) * float(Weights) - 0.5, 0.0, 15.0);
}

#ifdef LIST
// What the list changes of the source at uv, whose colour is texel.
vec3 ListChange(vec3 texel, vec2 uv) {
#ifdef LIST_ACROSS
    return texel - texture(list_source, uv).rgb;
#else
    return texture(list_source, uv).rgb;
#endif
}
#endif

// The game's bloom blur (PS 0x1bb84d0, and 0x1bb8d3c with the last frame): 32 taps along one axis,
// half a texel off centre, with a width picked by the depth term in alpha.
void main() {
    const vec2 uv = 0.5 * position + 0.5;
    const vec4 center = texture(source, uv);
#ifdef LIST
    const float depth_term = abs(center.a);
#else
    const float depth_term = center.a;
#endif
    const float row = RowOf(depth_term);
    TapWeights weights = WeightsAt(row);
    vec3 sum = vec3(0.0);
#ifdef LIST
    // The world's depth term at the texel. Where its row is another, the change is the sum less the
    // world's by its own weights.
    const float world_term = center.a < 0.0 ? texture(list_source, uv).a : depth_term;
    const float world_row = RowOf(world_term);
    const bool rows = world_row != row;
    TapWeights world_weights = WeightsAt(world_row);
    vec3 list_sum = vec3(0.0);
    bool changed = rows;
    for (uint i = 0u; i < Weights; i++) {
        const vec2 before_uv = uv - float(i) * step_size;
        const vec2 after_uv = uv + float(i + 1u) * step_size;
        const vec4 before = i == 0u ? center : texture(source, before_uv);
        const vec4 after = texture(source, after_uv);
        const vec3 pair = before.rgb + after.rgb;
        const float weight = weights.rows.x + weights.rows.y;
        NextTap(weights);
        float world_weight = weight;
        if (rows) {
            world_weight = world_weights.rows.x + world_weights.rows.y;
            NextTap(world_weights);
            list_sum += (weight - world_weight) * pair;
        }
        if (before.a < 0.0) {
            list_sum += world_weight * ListChange(before.rgb, before_uv);
            changed = true;
        }
        if (after.a < 0.0) {
            list_sum += world_weight * ListChange(after.rgb, after_uv);
            changed = true;
        }
        sum += weight * pair;
    }
#else
    for (uint i = 0u; i < Weights; i++) {
        const vec3 pair = (i == 0u ? center.rgb : texture(source, uv - float(i) * step_size).rgb) +
                          texture(source, uv + float(i + 1u) * step_size).rgb;
        sum += (weights.rows.x + weights.rows.y) * pair;
        NextTap(weights);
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
        // The game's 10_11_11 FLOAT bloom images hold nothing under 0: the fade stops there, for
        // the bloom without the list's change too, and the change is what lies between the two.
        const vec3 world = max(sum - list_sum, vec3(0.0));
        sum = max(sum, vec3(0.0));
        list_sum = sum - world;
#else
        // The game's 10_11_11 FLOAT bloom images hold nothing under 0: the fade stops there.
        sum = max(sum, vec3(0.0));
#endif
    }
    for (int c = 0; c < 3; c++) {
        if (isnan(sum[c]) || isinf(sum[c])) {
            sum[c] = 0.0;
        }
    }
#ifdef LIST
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
