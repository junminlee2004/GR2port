// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_GOOGLE_include_directive : require
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_ballot : require

#include "catcher.glsl"
#include "frame_texel.glsl"
#include "scene.glsl"

#include "texture_slots.glsl"
layout(set = 0, binding = 0) uniform texture2D textures[];
layout(set = 0, binding = 1) uniform sampler texture_sampler;

layout(push_constant) uniform Constants {
    Draws scene_draws;
    Characters scene_characters;
    Decals scene_decals;
    Light light;
    vec2 target_inverse;
    CATCHER_PUSH
};

layout(location = 3) in vec2 texcoord;
layout(location = 7) flat in uint draw_index;
#ifdef CHARACTER_MOTION
layout(location = 8) in vec3 current_clip;
layout(location = 9) in vec3 last_clip;
#ifdef CHARACTER_WARP
// Motion Warp's characters (FrameGeneration::BeginCharacters): the frame's picture without the HUD
// and the scene's depth.
layout(set = 1, binding = 0) uniform sampler2D picture;
layout(set = 1, binding = 1) uniform sampler2D scene_depth;
// The colour where this frame shows the pixel's surface, in alpha 1 where the surface shows there
// and 0 where a nearer one hides it.
layout(location = 0) out vec4 colour;
// The surface shows where its depth is at least this share of the scene's.
const float ShownDepth = 0.995;
#else
// The pixel's place in the last frame's clip space less its place in this frame's, in z how much of
// that motion Motion Warp carries on (character.vert's Steadiness), and 1 in alpha. A place behind
// the last frame's camera, or a motion past MaxMotion, is unmeasured: zeros.
layout(location = 11) in float steadiness;
layout(location = 0) out vec4 motion;
#endif
#endif

vec4 Sample(uint handle, vec2 uv) {
    return texture(sampler2D(textures[nonuniformEXT(handle & TextureSlotMask)], texture_sampler),
                   uv);
}

// A character's depth for the ambient occlusion: the pixels G2_CH_Main keeps, past its alpha step
// and its screen door, as character.frag decides them. With INTERIOR, a G2_CH_Interior draw's,
// which keeps every pixel: its Character holds other constants in their place.
void Shade(uint draw) {
#ifndef INTERIOR
    Characters table = scene_characters;
    const uint index = scene_draws.draws[draw].material - 1u;
    const vec2 uv = texcoord;
    if (table.characters[index].alpha_step != 0u) {
        const float mask = Sample(scene_draws.draws[draw].texture, uv).a;
        const vec2 height_uv =
            table.characters[index].normal_offset + table.characters[index].normal_repeat * uv;
        const float height = pow(abs(Sample(table.characters[index].normal_map, height_uv).a), 2.2);
        if (table.characters[index].alpha_reference >= height * mask) {
            discard;
        }
    }
#endif
#ifdef CHARACTER_WARP
    // The screen door's holes show what is behind in the frame, which the depth below finds.
    const vec2 ndc = current_clip.xy / current_clip.z;
    const vec2 shown = vec2(0.5 * ndc.x + 0.5, 0.5 - 0.5 * ndc.y);
    // A frame smaller than the scene's images (DynamicResolution) lies in their top left.
    const vec2 frame = light.scene_size;
    const vec2 image = vec2(textureSize(scene_depth, 0));
    const vec2 scene_shown =
        mix(shown, FrameTexel(shown * frame, frame, image) / image, lessThan(frame, image));
    const bool showing =
        gl_FragCoord.z >= ShownDepth * textureLod(scene_depth, scene_shown, 0.0).r;
    colour = vec4(textureLod(picture, shown, 0.0).rgb, showing ? 1.0 : 0.0);
#else
#ifndef INTERIOR
    const vec2 punch = table.characters[index].punch_through;
    const float seed =
        256.0 * punch.x * (0.0771356 * gl_FragCoord.x + 0.00888381 * gl_FragCoord.y) + 1e-7;
    if (punch.y < fract(fract(abs(123456792.0 / seed)) * abs(seed))) {
        discard;
    }
#endif
#ifdef CHARACTER_MOTION
    const vec2 moved = last_clip.xy / last_clip.z - current_clip.xy / current_clip.z;
    motion = last_clip.z > 0.0 && all(lessThan(abs(moved), vec2(MaxMotion)))
                 ? vec4(moved, steadiness, 1.0)
                 : vec4(0.0);
#endif
#endif
}

// A wave can hold the pixels of several draws. It shades one draw's pixels at a time, so the draw's
// constants and textures load once for the wave, into scalar registers. It takes at most one turn a
// lane, whatever the driver makes of the turns: a lane no turn reached shades its own draw.
void main() {
    for (uint turn = 0u; turn < gl_SubgroupSize; turn++) {
        const uint draw = subgroupBroadcastFirst(draw_index);
        if (draw == draw_index) {
            Shade(draw);
            return;
        }
    }
    CatcherCountLanes(CountCharacterDepthTurns)
    Shade(draw_index);
}
