// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's enemy core vertex program 0x1b31b24: the position through WorldViewProj in constants
// 16-31, and for the pixel program the tangent and normal turned by World in constants 0-15, the
// direction to WorldCamPos in constants 32-34 and the texture coordinates. With SKINNED the program
// 0x1b31fb0, where the vertex's four bones first move the position and turn the normal, each blended
// row over its length. The tangent is not skinned.
#version 460
#extension GL_GOOGLE_include_directive : require

#include "enemy_vertex.glsl"
#ifdef SKINNED
#include "enemy_skin.glsl"
#endif

// The unit tangent and the tangent's w; the normal and the direction's x; the direction's y and z,
// and the texture coordinates.
layout(location = 0) out vec4 attr0;
layout(location = 1) out vec4 attr1;
layout(location = 2) out vec4 attr2;

#ifdef SKINNED
// A blended row times the normal, over the length of all four of the row's values.
float SkinnedNormal(vec4 row, vec3 normal) {
    return (1.0 / sqrt(row.w * row.w + (row.z * row.z + (row.y * row.y + row.x * row.x)))) *
           SkinnedDirection(row, normal);
}
#endif

void main() {
    const Address draw = DrawAddress();
    VertexConstants constants = VertexConstants(draw);
    EnemyMesh mesh = EnemyMesh(AddressAt(draw, EnemyMeshOffset));
    gl_Position = vec4(0.0);
    // A record with vertex address 0 collapses every vertex to position 0.
    if (IsNull(mesh.vertices)) {
        return;
    }
    vec3 position = ElementVec3(mesh, mesh.elements[SemanticPosition]);
    vec3 normal = EnemyNormal(mesh);
    const vec2 texcoord = ElementTexcoord(mesh, mesh.elements[SemanticTexcoord0]);
    const vec4 tangent = ElementVec4(mesh, mesh.elements[SemanticTangent]);
#ifdef SKINNED
    const mat3x4 rows = BlendedBones(mesh);
    position = SkinnedPoint(rows, position);
    normal = vec3(SkinnedNormal(rows[0], normal), SkinnedNormal(rows[1], normal),
                  SkinnedNormal(rows[2], normal));
#endif

    gl_Position = ClipPosition(constants, 16u, position);
    const vec3 camera = vec3(constants.constants[32], constants.constants[33],
                             constants.constants[34]);
    const vec3 direction = camera - TransformPoint(constants, 0u, position);
    attr0 = vec4(UnitVector(TransformDirection(constants, 0u, tangent.xyz)), tangent.w);
    attr1 = vec4(TransformDirection(constants, 0u, normal), direction.x);
    attr2 = vec4(direction.yz, texcoord);
}
