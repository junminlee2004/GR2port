// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the pixel programs of the world's surfaces and the characters share.

#include "texture_slots.glsl"
layout(set = 0, binding = 0) uniform texture2D textures[];
layout(set = 0, binding = 1) uniform sampler texture_sampler;

vec4 Sample(uint handle, vec2 uv) {
    return texture(sampler2D(textures[nonuniformEXT(handle & TextureSlotMask)], texture_sampler),
                   uv);
}

vec2 Transformed(vec4 transform, vec2 uv) {
    return transform.xy + transform.zw * uv;
}

// The unit normal that faces the eye and leans by lean across the screen.
vec3 FacingNormal(vec2 lean) {
    return normalize(vec3(lean, sqrt(max(0.0, 1.0 - dot(lean, lean)))));
}

// The game's packed normal: the direction of xy, with the length sqrt(0.5 - 0.5 z).
vec2 PackNormal(vec3 n) {
    return n.xy * inversesqrt(max(dot(n.xy, n.xy), 1e-6)) * sqrt(abs(0.5 - 0.5 * n.z));
}

// A screen door fades a surface in. The game's depth runs the other way from this one.
bool ScreenDoorShut(float threshold) {
    const float seed = 256.0 * (0.0771356 * gl_FragCoord.x + 0.00888381 * gl_FragCoord.y) *
                           (1.0 - gl_FragCoord.z) +
                       1e-7;
    return threshold < fract(fract(abs(123456792.0 / seed)) * abs(seed));
}

// As ScreenDoorShut, for a character's punch_through: its own pattern in x and the threshold in y.
bool CharacterDoorShut(vec2 punch) {
    const float seed =
        256.0 * punch.x * (0.0771356 * gl_FragCoord.x + 0.00888381 * gl_FragCoord.y) + 1e-7;
    return punch.y < fract(fract(abs(123456792.0 / seed)) * abs(seed));
}

// Parallax occlusion mapping through the normal map's alpha: 8 to 14 steps along direction, then
// the crossing of the last two steps' lines. dx and dy are start's derivatives, taken outside any
// branch: inside one they are undefined, and Intel's Windows driver then loses the device.
vec2 Parallax(uint handle, vec2 start, vec2 dx, vec2 dy, vec2 direction, float facing) {
    // A broken normal's facing still takes at most the 20 steps of -1.
    const int steps = clamp(int(14.0 - 6.0 * facing), 0, 20);
    const float step_size = 1.0 / float(steps);
    vec2 uv = start;
    float level = 1.0;
    float height = 0.0;
    float last_height = 1.0;
    for (int i = 0; i < steps; i++) {
        uv -= direction * step_size;
        height = textureGrad(
                     sampler2D(textures[nonuniformEXT(handle & TextureSlotMask)], texture_sampler),
                     uv, dx, dy)
                     .a;
        level -= step_size;
        if (height > level) {
            break;
        }
        last_height = height;
    }
    const float last_level = level + step_size;
    const float last_gap = last_level - last_height;
    const float gap = level - height;
    const float hit =
        last_gap != gap ? (level * last_gap - last_level * gap) / (last_gap - gap) : 0.0;
    return start - direction * (1.0 - hit);
}
