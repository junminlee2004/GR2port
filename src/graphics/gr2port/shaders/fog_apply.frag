// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require

#include "scene.glsl"

// With PANES the program runs on the glass panes' triangles: its set and its constant follow
// their vertex program's.
#ifdef PANES
#define FOG_SET 2
#define FOG_OFFSET 32
#else
#define FOG_SET 0
#define FOG_OFFSET 0
#endif

layout(set = FOG_SET, binding = 0) uniform sampler2D scene_depth;
layout(set = FOG_SET, binding = 1) uniform sampler3D scattered;
#ifdef BEHIND
layout(set = FOG_SET, binding = 2) uniform sampler2D scene_color;
#endif

layout(push_constant) uniform Constants {
    layout(offset = FOG_OFFSET) Fog fog;
};

layout(location = 0) out vec4 color;

// The game's FogRender (CS 0x1c2b88c) as a blend: the scene times 1 - color.a, plus color.rgb. With
// BEHIND the program reads the scene and writes the blend's result, with the scene's alpha.
void main() {
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    // The frame's size, in the top left of the images (DynamicResolution).
    const vec2 size = fog.scene_size;
    // Reverse depth to the game's depth.
    const float z = 1.0 - texelFetch(scene_depth, pixel, 0).r;
    const float distance_to_eye = 1.0 / (fog.apply_depth.x * (2.0 * z - 1.0) + fog.apply_depth.y);
    const vec2 uv = (vec2(pixel) + 0.5) / size;
    const float slice =
        sqrt(clamp((distance_to_eye - fog.apply_depth.z) * fog.apply_depth.w, 0.0, 1.0));
    const vec4 fogged = textureLod(scattered, vec3(uv, slice), 0.0);
    // Most places have neither the fog below a height nor the fade to a colour.
    float shown = fogged.a;
    if (fog.puddle_density != 0.0) {
        const vec2 ndc = vec2(2.0 * uv.x - 1.0, 1.0 - 2.0 * uv.y);
        const vec3 position =
            (fog.view_to_rotated *
             vec4(distance_to_eye * ndc * fog.projection.xy, -distance_to_eye, 1.0))
                .xyz;
        const float low = min(fog.eye.y, position.y);
        const float high = max(fog.eye.y, position.y);
        const float below = clamp((fog.puddle_height - low) / (high - low), 0.0, 1.0);
        shown = min(shown,
                    exp(-fog.puddle_density *
                        min(fog.puddle_range, length(fog.eye.xyz - position) * below)));
    }
    color = vec4(fogged.rgb, 1.0 - shown);
    if (fog.apply_color.w != 0.0) {
        const float fade = fog.apply_color.w * clamp(-log(shown), 0.0, 1.0);
        color = vec4(mix(fogged.rgb, fog.apply_color.rgb, fade), 1.0 - (1.0 - fade) * shown);
    }
#ifdef BEHIND
    const vec4 scene = texelFetch(scene_color, pixel, 0);
    color = vec4(scene.rgb * (1.0 - color.a) + color.rgb, scene.a);
#endif
}
