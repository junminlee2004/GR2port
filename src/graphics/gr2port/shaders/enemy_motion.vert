// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The clip positions of the enemy lists the characters' depth takes, for the upscalers and Motion
// Warp: the position of the nevi body, boss and core vertex programs (enemy.vert, enemy_boss.vert,
// enemy_core.vert and their skinned programs), which the vertex keeps in the frame's clip history
// and finds in the last frame's, as character.vert does the Character list's. With ENEMY_WARP the
// vertex goes on by share of its motion since the last frame instead, at this frame's depth, into
// Motion Warp's frame.
#version 460
#extension GL_GOOGLE_include_directive : require

#define ENEMY_MOTION
#include "enemy_boss.glsl"
#include "enemy_skin.glsl"

// The push constant's program: the list's kind, then a bit that skins the position.
const uint ProgramBoss = 1u;
const uint ProgramCore = 2u;
// The cores' WorldViewProj; their World starts the constants, as the body's does.
const uint CoreWorldViewProj = 16u;
// The record's clip history places, after its mesh (Scene::EnemyDraw).
const uint ClipHistoryWord = 224u;
const uint NoClipHistory = 0xffffffffu;
// Where the last frame's clip positions are found (renderer.cpp): in its clip history, or with
// LastClipHeld where they are. Otherwise they are unknown, and the pixels move with the camera.
const uint LastClipKept = 1u;
const uint LastClipHeld = 2u;

// The clip position's x, y and w.
layout(location = 8) out vec3 current_clip;
#ifndef ENEMY_WARP
// The last frame's, with a w of 0 where it is unknown.
layout(location = 9) out vec3 last_clip;
#endif

void main() {
    const Address draw = DrawAddress();
    EnemyConstants constants = EnemyConstants(draw);
    EnemyWords words = EnemyWords(draw);
    EnemyMesh mesh = EnemyMesh(AddressAt(draw, EnemyMeshOffset));
    gl_Position = vec4(0.0);
    // A record with vertex address 0 collapses every vertex to position 0.
    if (IsNull(mesh.vertices)) {
        return;
    }
    const uint last = words.words[ClipHistoryWord + 1u];
    const bool known =
        last_clip_mode == LastClipHeld || (last_clip_mode == LastClipKept && last != NoClipHistory);
#ifdef ENEMY_WARP
    // Motion Warp's gather moves a draw whose motion is unknown with the pixels around.
    if (!known) {
        return;
    }
#endif
    const uint kind = program >> 1;
    vec3 position = uintBitsToFloat(ElementWords(mesh, mesh.elements[SemanticPosition]).xyz);
    if ((program & 1u) != 0u) {
        const vec4 weights = SkinWeights(mesh);
        const uvec4 bones = SkinBones(mesh);
        const vec4 row0 = BlendedRow(mesh, weights, bones, 0u);
        const vec4 row1 = BlendedRow(mesh, weights, bones, 1u);
        const vec4 row2 = BlendedRow(mesh, weights, bones, 2u);
        position = vec3(SkinnedRow(row0, position), SkinnedRow(row1, position),
                        SkinnedRow(row2, position));
    }
    // The bodies' displacement along the unskinned normal, placed by texture coordinates 3, the
    // boss's by coordinates 1.
    if (kind != ProgramCore && (words.words[Flags] & FlagDisplace) != 0u) {
        const vec4 color = uintBitsToFloat(ElementWords(mesh, mesh.elements[SemanticColor]));
        const vec3 normal =
            2.0 * uintBitsToFloat(ElementWords(mesh, mesh.elements[SemanticNormal]).xyz) + -1.0;
        const vec2 place =
            Texcoord(mesh, kind == ProgramBoss ? SemanticTexcoord1 : SemanticTexcoord3);
        position = Displaced(constants, mesh, position, normal, place, color.r);
    }
    const vec4 clip =
        ClipPosition(constants, kind == ProgramCore ? CoreWorldViewProj : WorldViewProj, position);
    gl_Position = clip;
    current_clip = clip.xyw;
    const uint vertex = uint(gl_VertexIndex);
    vec3 before = vec3(0.0);
    if (last_clip_mode == LastClipHeld) {
        before = clip.xyw;
    } else if (known) {
        const uint at = 3u * (last + vertex);
        before = vec3(last_clip_history.values[at], last_clip_history.values[at + 1u],
                      last_clip_history.values[at + 2u]);
    }
#ifdef ENEMY_WARP
    // Motion Warp's frame: the vertex goes on by share of its motion since the last frame, at this
    // frame's depth. It goes on in clip space, before the divide by w: the nevi pass close by the
    // camera, and a vertex just in front of its plane in the last frame had a place on the screen
    // far outside it, which, carried on, threw the vertex across the screen.
    if (before.z > 0.0) {
        const vec3 moved = clip.xyw + share * (clip.xyw - before);
        gl_Position = vec4(moved.xy, clip.z / clip.w * moved.z, moved.z);
    }
#else
    const uint history = words.words[ClipHistoryWord];
    if (history != NoClipHistory) {
        const uint at = 3u * (history + vertex);
        clip_history.values[at] = clip.x;
        clip_history.values[at + 1u] = clip.y;
        clip_history.values[at + 2u] = clip.w;
    }
    last_clip = before;
#endif
}
