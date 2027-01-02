// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require

// A shadow caster's vertex. With ALPHA_TEST, an alpha-tested caster's.

// An index of a merged run (MergedDraws) holds the vertex in its lower 16 bits and the caster's
// record, less the base instance, in its upper 16.
#ifdef OWN_DRAW
// A draw on its own has its record in the base instance alone, which lets the driver load what the
// program reads of it once a draw instead of for every vertex.
#define VERTEX_INDEX uint(gl_VertexIndex)
#define DRAW_RECORD uint(gl_BaseInstance)
#else
#include "merged_index.glsl"
#endif
#include "scene.glsl"
#include "shadow_budget.glsl"
#include "vertex.glsl"

layout(push_constant) uniform Constants {
    Casters scene_casters;
    Shadows shadows;
    uint cascade;
    // The cascade's view-projection of the first table, which most casters take, or with PUSHED of
    // each: a vertex would load them from memory.
#ifdef PUSHED
    layout(offset = 32) mat4 table_projection[CasterTables];
#else
    layout(offset = 32) mat4 first_projection;
#endif
};

#ifdef ALPHA_TEST
layout(location = 0) out vec2 texcoord;
layout(location = 1) flat out uint texture_index;
layout(location = 2) flat out float alpha_reference;
layout(location = 3) flat out float fade;
#endif

// A caster in one cascade, as the game's vertex program draws it: the skinned position, the world
// matrix, then the cascade's view-projection, with depth clamped to the near plane (pancaking).
void main() {
    Casters caster = CasterAt(scene_casters, DRAW_RECORD);
    // The record loads before the first test, so that a draw waits for it once.
    const Address vertices = caster.casters[0].vertices;
    const uint stride = caster.casters[0].stride;
    const uint table = caster.casters[0].table;
    const uint bones = caster.casters[0].bones;
    const Address skin = caster.casters[0].skin;
    const Address palette = caster.casters[0].palette;
    const uint position_element = caster.casters[0].position;
    const mat4 world_matrix = caster.casters[0].world;
    // A blanked record, or a caster of a table past the cascade's, draws nothing.
    if (!Loadable(vertices, bones, skin, palette) || table >= CasterTables) {
        gl_Position = vec4(0.0);
        return;
    }
    vec3 model = LoadPosition(vertices, stride, position_element);
    if (bones != 0u) {
        model = SkinPosition(model, skin, palette, bones);
    }
    const vec4 world = world_matrix * vec4(model, 1.0);
#ifdef PUSHED
    vec4 clip = (table == 0u   ? table_projection[0]
                 : table == 1u ? table_projection[1]
                               : table_projection[2]) *
                world;
#else
    vec4 clip;
    if (table == 0u) {
        clip = first_projection * world;
    } else {
        clip = shadows.view_projection[cascade * CasterTables + table] * world;
    }
#endif
    if (clip.w > 0.5) {
        clip.z = max(-clip.w, clip.z);
    }
    // OpenGL depth, -w to w, to Vulkan depth, 0 to w.
    clip.z = 0.5 * (clip.z + clip.w);
    gl_Position = ShadowBudgeted(clip, AddressAt(Address(shadows), ShadowBudgetOffset));
#ifdef ALPHA_TEST
    texcoord = LoadTexcoord(vertices, stride, caster.casters[0].texcoord);
    texture_index = caster.casters[0].texture;
    alpha_reference = caster.casters[0].alpha_reference;
    fade = caster.casters[0].fade;
#endif
}
