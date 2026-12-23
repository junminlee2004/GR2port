// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_GOOGLE_include_directive : require
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_ballot : require

#include "catcher.glsl"
#include "scene.glsl"
#include "surface.glsl"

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
#ifdef CHARACTER_WARP
#define MOTION_WARP
#else
// character.vert's Steadiness.
layout(location = 11) in float steadiness;
#endif
#include "motion_pixel.glsl"
#endif

// Keeps the pixels character.frag keeps, past the alpha step and the screen door. INTERIOR keeps
// every pixel: a G2_CH_Interior draw's Character holds other constants in their place.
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
    WriteShown(light.scene_size);
#else
#ifndef INTERIOR
    if (CharacterDoorShut(table.characters[index].punch_through)) {
        discard;
    }
#endif
#ifdef CHARACTER_MOTION
    WriteMotion(steadiness);
#endif
#endif
}

// Shades one draw's pixels of the wave at a time, as character.frag. A lane no turn reached shades
// its own draw.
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
