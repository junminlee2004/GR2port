// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The motion of world_motion.vert's draws, into the upscaler's and frame generation's motion
// (Velocity::MotionImage) where the scene shows them: where the scene's depth is the draw's own
// and no character is in front.
#version 460
#extension GL_GOOGLE_include_directive : require

#include "scene.glsl"

layout(set = 0, binding = 0) uniform sampler2D scene_depth;
layout(set = 0, binding = 1) uniform sampler2D character_depth;
#ifdef MARKS
// Motion Warp's marks of the pixels that hold the draws' motion (scene.glsl's MotionMarkBit).
layout(set = 0, binding = 2, r32ui) uniform uimage2D motion_marks;
#endif

layout(location = 8) in vec3 current_clip;
layout(location = 9) in vec3 last_clip;
// The pixel's place in the last frame's clip space less its place in this frame's.
layout(location = 0) out vec2 motion;

// The scene shows the draw where its depth is within this share of the scene's.
const float SameDepth = 0.001;

void main() {
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    const float depth = texelFetch(scene_depth, pixel, 0).r;
    const vec2 moved = last_clip.xy / last_clip.z - current_clip.xy / current_clip.z;
    if (abs(gl_FragCoord.z - depth) > SameDepth * depth ||
        texelFetch(character_depth, pixel, 0).r > depth || last_clip.z <= 0.0 ||
        any(greaterThanEqual(abs(moved), vec2(MaxMotion)))) {
        discard;
    }
    motion = moved;
#ifdef MARKS
    imageAtomicOr(motion_marks, pixel / MotionMarkPixels, MotionMarkBit(pixel) << MovingMarkShift);
#endif
}
