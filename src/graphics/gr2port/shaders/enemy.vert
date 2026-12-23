// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's nevi body vertex program 0x1b3277c: the position, displaced along the normal when the
// flags say so, through WorldViewProj, and for the pixel program the tangent, normal and position
// in view space through WorldView, the normal through World, the mesh's position, tangent,
// normal and colour's alpha, and three sets of texture coordinates. With SKINNED the program
// 0x1b33984, whose position the vertex's four bones move before the displacement; the outputs' mesh
// position, normal, tangent and binormal are not skinned. With ENEMY_BOSS the boss variant's
// 0x1b33000, or skinned 0x1b344ec: texture coordinates 1 place the displacement, and the outputs
// also have them and the binormal in view space.
#version 460
#extension GL_GOOGLE_include_directive : require

#include "enemy_body.glsl"
#ifdef SKINNED
#include "enemy_skin.glsl"
#endif

// The view tangent and the tangent's w; the normal and the colour's alpha; the tangent.
layout(location = 0) out vec4 attr0;
layout(location = 1) out vec4 attr1;
layout(location = 2) out vec4 attr2;
#ifdef ENEMY_BOSS
// The view binormal and the binormal's w.
layout(location = 3) out vec4 attr_binormal;
const int Next = 4;
#else
const int Next = 3;
#endif
// The view normal and the view position's x; the view position's y and z and the world normal's x
// and y; the world normal's z and the mesh's position; texture coordinates 0 and 2; coordinates 3
// and the boss's 1.
layout(location = Next) out vec4 attr3;
layout(location = Next + 1) out vec4 attr4;
layout(location = Next + 2) out vec4 attr5;
layout(location = Next + 3) out vec4 attr6;
layout(location = Next + 4) out vec4 attr7;

void main() {
    const Address draw = DrawAddress();
    VertexConstants constants = VertexConstants(draw);
    EnemyWords words = EnemyWords(draw);
    EnemyMesh mesh = EnemyMesh(AddressAt(draw, EnemyMeshOffset));
    gl_Position = vec4(0.0);
    // A record with vertex address 0 collapses every vertex to position 0.
    if (IsNull(mesh.vertices)) {
        return;
    }
    const vec4 color = ElementVec4(mesh, mesh.elements[SemanticColor]);
    const vec4 tangent = ElementVec4(mesh, mesh.elements[SemanticTangent]);
    const vec3 normal = EnemyNormal(mesh);
    const vec3 position = ElementVec3(mesh, mesh.elements[SemanticPosition]);
#ifdef ENEMY_BOSS
    const vec2 texcoord0 = ElementTexcoord(mesh, mesh.elements[SemanticTexcoord0]);
    const vec2 texcoord2 = ElementTexcoord(mesh, mesh.elements[SemanticTexcoord2]);
    const vec2 texcoord3 = ElementTexcoord(mesh, mesh.elements[SemanticTexcoord3]);
    const vec2 texcoord1 = Texcoord(mesh, SemanticTexcoord1);
    const vec4 binormal = ElementVec4(mesh, mesh.elements[SemanticBinormal]);
    const vec2 displacement_place = texcoord1;
#else
    const vec2 texcoord3 = Texcoord(mesh, SemanticTexcoord3);
    const vec2 displacement_place = texcoord3;
#endif

    vec3 moved = position;
#ifdef SKINNED
    moved = SkinnedPoint(BlendedBones(mesh), moved);
#endif
    if ((words.words[Flags] & FlagDisplace) != 0u) {
        moved = Displaced(constants, mesh, moved, normal, displacement_place, color.r);
    }
#ifndef ENEMY_BOSS
    // After the displacement, as in the game's program.
    const vec2 texcoord0 = Texcoord(mesh, SemanticTexcoord0);
    const vec2 texcoord2 = Texcoord(mesh, SemanticTexcoord2);
#endif
    gl_Position = ClipPosition(constants, WorldViewProj, moved);
    const vec3 view_position = TransformPoint(constants, WorldView, moved);
    const vec3 view_normal = UnitVector(TransformDirection(constants, WorldView, normal));
    const vec3 view_tangent = UnitVector(TransformDirection(constants, WorldView, tangent.xyz));
#ifdef ENEMY_BOSS
    const vec3 view_binormal = UnitVector(TransformDirection(constants, WorldView, binormal.xyz));
#endif
    const vec3 world_normal = TransformDirection(constants, World, normal);
    attr0 = vec4(view_tangent, tangent.w);
    attr1 = vec4(normal, color.a);
    attr2 = tangent;
#ifdef ENEMY_BOSS
    attr_binormal = vec4(view_binormal, binormal.w);
#endif
    attr3 = vec4(view_normal, view_position.x);
    attr4 = vec4(view_position.yz, world_normal.xy);
    attr5 = vec4(world_normal.z, position);
    attr6 = vec4(texcoord0, texcoord2);
#ifdef ENEMY_BOSS
    attr7 = vec4(texcoord3, texcoord1);
#else
    attr7 = vec4(texcoord3, 0.0, 0.0);
#endif
}
