// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The pixels of enemy_motion.vert's draws: their motion since the last frame, or with ENEMY_WARP
// their colour in Motion Warp's frame, as character_depth.frag gives the Character list's.
#version 460
#extension GL_GOOGLE_include_directive : require

#include "frame_texel.glsl"
#include "scene.glsl"

layout(location = 8) in vec3 current_clip;
#ifdef ENEMY_WARP
// The frame's picture without the HUD and the scene's depth (FrameGeneration::BeginCharacters).
layout(set = 1, binding = 0) uniform sampler2D picture;
layout(set = 1, binding = 1) uniform sampler2D scene_depth;
// The colour where this frame shows the pixel's surface, in alpha 1 where the surface shows there
// and 0 where a nearer one hides it.
layout(location = 0) out vec4 colour;
// The surface shows where its depth is at least this share of the scene's.
const float ShownDepth = 0.995;
// After enemy_vertex.glsl's push constants: the size of the frame's world, which Dynamic
// Resolution draws into the top left of the scene's images.
layout(push_constant) uniform Push {
    layout(offset = 36) float frame_width;
    float frame_height;
};
#else
layout(location = 9) in vec3 last_clip;
// The pixel's place in the last frame's clip space less its place in this frame's, in z how much of
// that motion Motion Warp carries on, and 1 in alpha, as character_depth.frag gives them: all of an
// enemy's motion. A place behind the last frame's camera, or unknown, or a motion past MaxMotion,
// is unmeasured: zeros.
layout(location = 0) out vec4 motion;
#endif

void main() {
#ifdef ENEMY_WARP
    const vec2 ndc = current_clip.xy / current_clip.z;
    const vec2 shown = vec2(0.5 * ndc.x + 0.5, 0.5 - 0.5 * ndc.y);
    // A frame smaller than the scene's images (DynamicResolution) lies in their top left.
    const vec2 frame = vec2(frame_width, frame_height);
    const vec2 image = vec2(textureSize(scene_depth, 0));
    const vec2 scene_shown =
        mix(shown, FrameTexel(shown * frame, frame, image) / image, lessThan(frame, image));
    const bool showing =
        gl_FragCoord.z >= ShownDepth * textureLod(scene_depth, scene_shown, 0.0).r;
    colour = vec4(textureLod(picture, shown, 0.0).rgb, showing ? 1.0 : 0.0);
#else
    const vec2 moved = last_clip.xy / last_clip.z - current_clip.xy / current_clip.z;
    motion = last_clip.z > 0.0 && all(lessThan(abs(moved), vec2(MaxMotion)))
                 ? vec4(moved, 1.0, 1.0)
                 : vec4(0.0);
#endif
}
