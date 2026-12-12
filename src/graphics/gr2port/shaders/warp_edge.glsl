// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Motion Warp carries each place of the frame on by its motion. Near the edge of the frame that a
// motion comes from, nothing lies beyond the edge to follow the picture in, and the edge's own
// pixels smeared across the gap in streaks. So a place there goes on by less, by its distance from
// that edge over EdgeReach at most, and the edge itself holds: the picture next to the edge
// stretches by half instead.

#ifndef WARP_EDGE_GLSL
#define WARP_EDGE_GLSL

const float EdgeReach = 2.0;

// ahead, the way a place goes on, as the frame's edges let it: from_low and from_high are the
// place's distances from the frame's low and high edges along each axis, in ahead's units.
vec2 AheadFromEdge(vec2 ahead, vec2 from_low, vec2 from_high) {
    const vec2 from_edge = mix(from_low, from_high, lessThan(ahead, vec2(0.0)));
    return ahead * clamp(from_edge / (EdgeReach * abs(ahead) + 1e-9), 0.0, 1.0);
}

// moved, where a vertex at clip goes on to, as the frame's edges let it: x, y and w of each.
vec3 ClipFromEdge(vec3 clip, vec3 moved) {
    if (clip.z <= 0.0 || moved.z <= 0.0) {
        return moved;
    }
    const vec2 place = clip.xy / clip.z;
    const vec2 ahead = AheadFromEdge(moved.xy / moved.z - place, place + 1.0, 1.0 - place);
    return vec3((place + ahead) * moved.z, moved.z);
}

#endif
