// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the motion passes of character_depth.frag and enemy_motion.frag write for a pixel: its motion
// since the last frame, or with MOTION_WARP its colour in Motion Warp's frame
// (FrameGeneration::BeginCharacters). Needs scene.glsl.

#include "frame_texel.glsl"

// The clip position's x, y and w, and the last frame's.
layout(location = 8) in vec3 current_clip;
#ifdef MOTION_WARP
// The frame's picture without the HUD, and the scene's depth.
layout(set = 1, binding = 0) uniform sampler2D picture;
layout(set = 1, binding = 1) uniform sampler2D scene_depth;
// The frame's colour at the pixel's surface, with alpha 1 where the surface shows there and 0 where
// a nearer one hides it.
layout(location = 0) out vec4 colour;
// The surface shows where its depth is at least this share of the scene's.
const float ShownDepth = 0.995;

// frame is the size of the frame's world in the scene's images.
void WriteShown(vec2 frame) {
    const vec2 ndc = current_clip.xy / current_clip.z;
    const vec2 shown = vec2(0.5 * ndc.x + 0.5, 0.5 - 0.5 * ndc.y);
    const vec2 scene_shown = ImageCoord(shown, frame, vec2(textureSize(scene_depth, 0)));
    const bool showing =
        gl_FragCoord.z >= ShownDepth * textureLod(scene_depth, scene_shown, 0.0).r;
    colour = vec4(textureLod(picture, shown, 0.0).rgb, showing ? 1.0 : 0.0);
}
#else
layout(location = 9) in vec3 last_clip;
// The pixel's place in the last frame's clip space less its place in this frame's, in z how much of
// that motion Motion Warp carries on, and 1 in alpha. Zeros where unmeasured: a last place behind
// the camera or unknown, or a motion past MaxMotion.
layout(location = 0) out vec4 motion;

void WriteMotion(float carried) {
    const vec2 moved = last_clip.xy / last_clip.z - current_clip.xy / current_clip.z;
    motion = last_clip.z > 0.0 && all(lessThan(abs(moved), vec2(MaxMotion)))
                 ? vec4(moved, carried, 1.0)
                 : vec4(0.0);
}
#endif
