// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require

#include "merged_index.glsl"
#include "scene.glsl"
#include "vertex.glsl"

layout(push_constant) uniform Constants {
    Draws scene_draws;
    Characters scene_characters;
    // The records the packet's character table has room for.
    layout(offset = 80) uint character_room;
};

// The cascades' coordinates before the divide, the model's normal and the texture coordinates.
layout(location = 0) out vec4 shadow_clip[3];
layout(location = 3) out vec3 model_normal;
layout(location = 4) out vec2 texcoord;
layout(location = 5) flat out uint draw_index;

// The game's opaque/Lambert vertex programs: WorldViewProj, the three ShadowProj and the normal,
// all from the model's space.
void main() {
    const uint record = DRAW_RECORD;
    Draws draw = DrawAt(scene_draws, record);
    draw_index = record;
    const Address vertices = draw.draws[0].vertices;
    const uint stride = draw.draws[0].stride;
    const uint bones = draw.draws[0].bones;
    const Address skin = draw.draws[0].skin;
    const Address palette = draw.draws[0].palette;
    const uint index = draw.draws[0].material - 1u;
    // A blanked record, or constants past the character table, draws nothing.
    if (!Loadable(vertices, bones, skin, palette) || index >= character_room) {
        gl_Position = vec4(0.0);
        return;
    }
    const Address blended = draw.draws[0].blended;
    vec4 model;
    if (bones != 0u && !IsNull(blended)) {
        // blend.comp skinned the vertex for all the instance's draws.
        model = vec4(BlendedPosition(blended, VERTEX_INDEX), 1.0);
        model_normal = BlendedNormal(blended, VERTEX_INDEX);
    } else {
        const uint normal_element = draw.draws[0].normal;
        model = vec4(LoadPosition(vertices, stride, draw.draws[0].position), 1.0);
        model_normal = (normal_element >> 8) != 0u ? LoadNormal(vertices, stride, normal_element)
                                                   : vec3(0.0, 0.0, 1.0);
        if (bones != 0u) {
            // The position and the normal take one blend of the bones.
            const BlendedBones rows = BlendBones(skin, palette, bones);
            model.xyz = Skinned(rows, model.xyz);
            model_normal = Turned(rows, model_normal);
        }
    }
    // The record's matrix puts the reversed depth, 1 near to 0 far, in z.
    gl_Position = draw.draws[0].world_view_projection * model;

    LambertConstants m = LambertConstants(Address(CharacterAt(scene_characters, index)));
    for (uint cascade = 0u; cascade < 3u; cascade++) {
        shadow_clip[cascade] = m.shadow_projection[cascade] * model;
    }
    texcoord = LoadTexcoord(vertices, stride, draw.draws[0].texcoord);
}
