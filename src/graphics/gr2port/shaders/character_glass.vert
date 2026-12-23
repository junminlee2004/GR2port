// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's character glass vertex program 0x1b29c84: the position through WorldViewProj, and for
// the pixel program the tangent and normal turned by WorldView to unit length, the view position,
// the texture coordinates, and the position moved 0.1 along the view normal through each of the
// three ShadowProj matrices. With SKINNED the program 0x1b2a340, where the vertex's four bones first
// move the position and turn the normal and tangent.
#version 460
#extension GL_GOOGLE_include_directive : require

#include "enemy_vertex.glsl"
#ifdef SKINNED
#include "enemy_skin.glsl"
#endif

// Scene::CharacterGlassDraw: 80 words of vertex constants, 28 of pixel constants, then the mesh.
const uint GlassDrawBytes = 560u;
const uint GlassMeshOffset = 432u;

// The vertex constants, Buffer0 in the program's metadata: u_m4WorldView, u_m4WorldViewProj, then
// u_m4ShadowProj0 to 2.
const uint WorldView = 0u;
const uint WorldViewProj = 16u;
const uint ShadowProj = 32u;

// The unit tangent and the tangent's w; the places in cascades 0, 1 and 2; the unit normal and the
// view position's x; the view position's y and z and the texture coordinates.
layout(location = 0) out vec4 attr0;
layout(location = 1) out vec4 attr1;
layout(location = 2) out vec4 attr2;
layout(location = 3) out vec4 attr3;
layout(location = 4) out vec4 attr4;
layout(location = 5) out vec4 attr5;

void main() {
    draw_index = uint(gl_BaseInstance);
    const Address draw = AddressAt(draws_address, draw_index, GlassDrawBytes);
    VertexConstants constants = VertexConstants(draw);
    EnemyMesh mesh = EnemyMesh(AddressAt(draw, GlassMeshOffset));
    gl_Position = vec4(0.0);
    // A record with vertex address 0 collapses every vertex to position 0.
    if (IsNull(mesh.vertices)) {
        return;
    }
    vec3 position = ElementVec3(mesh, mesh.elements[SemanticPosition]);
    vec3 normal = EnemyNormal(mesh);
    const vec2 texcoord = ElementTexcoord(mesh, mesh.elements[SemanticTexcoord0]);
    vec4 tangent = ElementVec4(mesh, mesh.elements[SemanticTangent]);
#ifdef SKINNED
    const mat3x4 rows = BlendedBones(mesh);
    position = SkinnedPoint(rows, position);
    normal = SkinnedVector(rows, normal);
    tangent.xyz = SkinnedVector(rows, tangent.xyz);
#endif

    gl_Position = ClipPosition(constants, WorldViewProj, position);
    const vec3 view_normal = TransformDirection(constants, WorldView, normal);
    const vec3 view_tangent = TransformDirection(constants, WorldView, tangent.xyz);
    const vec3 view_position = TransformPoint(constants, WorldView, position);
    const vec3 shadow_point = view_normal * 0.1 + position;
    attr0 = vec4(UnitVector(view_tangent), tangent.w);
    attr1 = TransformPoint4(constants, ShadowProj, shadow_point);
    attr2 = TransformPoint4(constants, ShadowProj + 16u, shadow_point);
    attr3 = TransformPoint4(constants, ShadowProj + 32u, shadow_point);
    attr4 = vec4(UnitVector(view_normal), view_position.x);
    attr5 = vec4(view_position.yz, texcoord);
}
