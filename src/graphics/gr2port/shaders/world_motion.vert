// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The Moving list's draws (Scene::DrawList::Moving), copies of the world draws that moved on their
// own since the last frame: the clip position through the draw's world-view-projection, and the
// last frame's through the one its world_view holds.
#version 460
#extension GL_GOOGLE_include_directive : require

// MergedDraws draws each list in merged runs whose records share a window of 65536. A run's
// indices hold their draw's record less the window's first, its base instance, in the upper 16 bits
// and the vertex in the lower.
#define VERTEX_INDEX (uint(gl_VertexIndex) & 0xffffu)
#define DRAW_RECORD (uint(gl_BaseInstance) + (uint(gl_VertexIndex) >> 16))
#include "scene.glsl"
#include "vertex.glsl"

layout(push_constant) uniform Constants {
    Draws scene_draws;
};

// The clip position's x, y and w, and the last frame's.
layout(location = 8) out vec3 current_clip;
layout(location = 9) out vec3 last_clip;

void main() {
    Draws draws = scene_draws;
    const Address vertices = draws.draws[DRAW_RECORD].vertices;
    const uint stride = draws.draws[DRAW_RECORD].stride;
    const uint bones = draws.draws[DRAW_RECORD].bones;
    const Address skin = draws.draws[DRAW_RECORD].skin;
    const Address palette = draws.draws[DRAW_RECORD].palette;
    gl_Position = vec4(0.0);
    if (!Loadable(vertices, bones, skin, palette)) {
        return;
    }
    const vec3 unskinned = LoadPosition(vertices, stride, draws.draws[DRAW_RECORD].position);
    const vec4 model =
        vec4(bones != 0u ? SkinPosition(unskinned, skin, palette, bones) : unskinned, 1.0);
    const vec4 clip = draws.draws[DRAW_RECORD].world_view_projection * model;
    gl_Position = clip;
    current_clip = clip.xyw;
    last_clip = (draws.draws[DRAW_RECORD].world_view * model).xyw;
}
