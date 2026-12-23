// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the skinned enemy and character glass vertex programs read beside enemy_vertex.glsl: the
// skin stream and the palette of bones, each three rows of a 3x4 matrix.

#include "enemy_vertex.glsl"
// Its rows only: the mesh's weights, bones and palette are read below.
#define SKIN_PALETTE_BONES_ONLY
#include "skin_palette.glsl"

// The skin stream at the vertex: four RGBA16 FLOAT weights, then four RGBA16 SINT bone indices.
vec4 SkinWeights(EnemyMesh mesh) {
    EnemyWords at = EnemyWords(AddressAt(mesh.skin, uint(gl_VertexIndex) * 16u));
    return vec4(unpackHalf2x16(at.words[0]), unpackHalf2x16(at.words[1]));
}

uvec4 SkinBones(EnemyMesh mesh) {
    EnemyWords at = EnemyWords(AddressAt(mesh.skin, uint(gl_VertexIndex) * 16u));
    return uvec4(uint(int(at.words[2] << 16) >> 16), uint(int(at.words[2]) >> 16),
                 uint(int(at.words[3] << 16) >> 16), uint(int(at.words[3]) >> 16));
}

// Row `row` of a bone's matrix: the palette holds 48 bytes a bone, addressed in 32 bits. A bone
// past the palette's bones (the stride's high 16 bits) reads zeros, as the game's buffer loads
// past it give; a count of 0 leaves the bones unbounded, for records made without one.
vec4 BoneRow(EnemyMesh mesh, uint bone, uint row) {
    const uint count = mesh.stride >> 16;
    const bool inside = count == 0u || bone < count;
    const uvec4 words =
        SkinRow(AddressAt(mesh.palette, 48u * (inside ? bone : 0u) + 16u * row)).row;
    return inside ? uintBitsToFloat(words) : vec4(0.0);
}

// A row of the four bones' matrices blended by the weights, bone 0 first.
vec4 BlendedRow(EnemyMesh mesh, vec4 weights, uvec4 bones, uint row) {
    vec4 blended = BoneRow(mesh, bones.x, row) * weights.x;
    blended = BoneRow(mesh, bones.y, row) * weights.y + blended;
    blended = BoneRow(mesh, bones.z, row) * weights.z + blended;
    blended = BoneRow(mesh, bones.w, row) * weights.w + blended;
    return blended;
}

// The three rows of the vertex's four bones, blended by its weights.
mat3x4 BlendedBones(EnemyMesh mesh) {
    const vec4 weights = SkinWeights(mesh);
    const uvec4 bones = SkinBones(mesh);
    return mat3x4(BlendedRow(mesh, weights, bones, 0u), BlendedRow(mesh, weights, bones, 1u),
                  BlendedRow(mesh, weights, bones, 2u));
}
