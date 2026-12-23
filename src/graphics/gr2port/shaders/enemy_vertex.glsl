// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the enemy vertex programs read: Scene::EnemyDraw, the game's vertex constants and then the
// mesh, and the mesh's elements at the vertex as the hardware's vertex fetch gives them.

#ifndef ENEMY_VERTEX_GLSL
#define ENEMY_VERTEX_GLSL

#extension GL_EXT_buffer_reference : require
#include "address.glsl"
#include "enemy_mesh.glsl"
#include "vertex_matrices.glsl"

layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer EnemyWords {
    uint words[];
};
#ifdef ENEMY_MOTION
#include "clip_history.glsl"
#endif
layout(push_constant) uniform Push {
    Address draws_address;
#ifdef ENEMY_MOTION
    // enemy_motion.vert's: this frame's clip history and the last frame's, how to find the last
    // positions (LastClipKept, LastClipHeld), the list's program and Motion Warp's share.
    ClipHistory clip_history;
    ClipHistory last_clip_history;
    uint last_clip_mode;
    uint program;
    float share;
#endif
};

// The engine's semantics of the mesh's elements.
const uint SemanticPosition = 0u;
const uint SemanticNormal = 2u;
const uint SemanticTexcoord0 = 8u;
const uint SemanticTangent = 14u;

// The game's vertex formats.
const uint FormatRg32Float = 2u;
const uint FormatRgb32Float = 3u;
const uint FormatRgba32Float = 4u;
const uint FormatRg16Float = 6u;
const uint FormatRgba16Float = 7u;
const uint FormatRgba16Unorm = 10u;
const uint FormatRg16Sint = 12u;
const uint FormatRgba16Sint = 13u;
const uint FormatRgba8Unorm = 16u;
const uint FormatR11G11B10Float = 20u;

layout(location = 15) flat out uint draw_index;

// The draw's record. The instance names it, and the pixel program reads the same record.
Address DrawAddress() {
    draw_index = uint(gl_BaseInstance);
    return AddressAt(draws_address, draw_index, EnemyDrawBytes);
}

// The element's words: the components its format holds, then 0, 0 and 1. An element holds a byte
// offset in its low 8 bits and the game's vertex format above, 0 for none.
uvec4 ElementWords(EnemyMesh mesh, uint element) {
    const uint one = floatBitsToUint(1.0);
    const uint format = element >> 8;
    if (format == 0u) {
        return uvec4(0u, 0u, 0u, one);
    }
    EnemyWords at = EnemyWords(AddressAt(AddressAt(mesh.vertices, element & 0xffu),
                                         uint(gl_VertexIndex) * (mesh.stride & 0xffffu)));
    if (format == FormatRg32Float) {
        return uvec4(at.words[0], at.words[1], 0u, one);
    }
    if (format == FormatRgb32Float) {
        return uvec4(at.words[0], at.words[1], at.words[2], one);
    }
    if (format == FormatRgba32Float) {
        return uvec4(at.words[0], at.words[1], at.words[2], at.words[3]);
    }
    if (format == FormatRg16Float) {
        return uvec4(floatBitsToUint(unpackHalf2x16(at.words[0])), 0u, one);
    }
    if (format == FormatRgba16Float) {
        return floatBitsToUint(vec4(unpackHalf2x16(at.words[0]), unpackHalf2x16(at.words[1])));
    }
    if (format == FormatRgba16Unorm) {
        return floatBitsToUint(vec4(unpackUnorm2x16(at.words[0]), unpackUnorm2x16(at.words[1])));
    }
    if (format == FormatRg16Sint) {
        const uint word = at.words[0];
        return uvec4(uint(int(word << 16) >> 16), uint(int(word) >> 16), 0u, 1u);
    }
    if (format == FormatRgba16Sint) {
        return uvec4(uint(int(at.words[0] << 16) >> 16), uint(int(at.words[0]) >> 16),
                     uint(int(at.words[1] << 16) >> 16), uint(int(at.words[1]) >> 16));
    }
    if (format == FormatRgba8Unorm) {
        return floatBitsToUint(unpackUnorm4x8(at.words[0]));
    }
    if (format == FormatR11G11B10Float) {
        // Each component's exponent and mantissa moved into a half float's.
        const uint word = at.words[0];
        return uvec4(floatBitsToUint(unpackHalf2x16((word << 4) & 0x7ff0u).x),
                     floatBitsToUint(unpackHalf2x16((word >> 7) & 0x7ff0u).x),
                     floatBitsToUint(unpackHalf2x16((word >> 17) & 0x7fe0u).x), one);
    }
    return uvec4(0u, 0u, 0u, one);
}

vec4 ElementVec4(EnemyMesh mesh, uint element) {
    return uintBitsToFloat(ElementWords(mesh, element));
}

vec3 ElementVec3(EnemyMesh mesh, uint element) {
    return uintBitsToFloat(ElementWords(mesh, element).xyz);
}

// The mesh's normal, which is stored from 0 to 1.
vec3 EnemyNormal(EnemyMesh mesh) {
    return 2.0 * ElementVec3(mesh, mesh.elements[SemanticNormal]) + -1.0;
}

// 16-bit integer texture coordinates, which the game's programs scale by 1/1024.
vec2 ElementTexcoord(EnemyMesh mesh, uint element) {
    return vec2(ivec2(ElementWords(mesh, element).xy)) * (1.0 / 1024.0);
}

#endif
