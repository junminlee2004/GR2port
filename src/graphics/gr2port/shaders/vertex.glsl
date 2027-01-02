// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Vertex pulling: a mesh's elements at VERTEX_INDEX, or with "Of" at a given vertex. An element
// holds a byte offset in its low 8 bits and, above them, an index into the game's vertex format
// table.

// A compute program, which has no gl_VertexIndex, and MergedDraws' programs define VERTEX_INDEX.
#ifndef VERTEX_INDEX
#define VERTEX_INDEX uint(gl_VertexIndex)
#endif

// Format indices of the game's vertex format table.
const uint FormatRg32Float = 2u;
const uint FormatRg16Float = 6u;
const uint FormatRgba16Float = 7u;
const uint FormatRg16Sint = 12u;
const uint FormatRgba16Unorm = 10u;
const uint FormatRgba8Unorm = 16u;

// The bits of a stride that hold it: a world draw's has WholeVertexStride's above them.
const uint VertexStrideMask = 0xffffu;

// The vertex's 32-bit offset from the element's address lets the loads take that address in scalar
// registers.
Words ElementOf(Address vertices, uint stride, uint element, uint vertex) {
    return Words(AddressAt(AddressAt(vertices, element & 0xffu),
                           (vertex & 0xffffffu) * (stride & VertexStrideMask)));
}

Words Element(Address vertices, uint stride, uint element) {
    return ElementOf(vertices, stride, element, VERTEX_INDEX);
}

// The position of vertex `vertex`.
vec3 LoadPositionOf(Address vertices, uint stride, uint position, uint vertex) {
    Words words = ElementOf(vertices, stride, position, vertex);
    if ((position >> 8) == FormatRgba16Float) {
        return vec3(unpackHalf2x16(words.words[0]), unpackHalf2x16(words.words[1]).x);
    }
    return uintBitsToFloat(uvec3(words.words[0], words.words[1], words.words[2]));
}

vec3 LoadPosition(Address vertices, uint stride, uint position) {
    return LoadPositionOf(vertices, stride, position, VERTEX_INDEX);
}

// A vertex's four bones blended by their weights, in the order of operations of the game's vertex
// programs: three rows, which skin its position and its directions alike. The skin stream holds
// four RGBA16 FLOAT weights, then four RGBA16 SINT bone indices.
struct BlendedBones {
    vec4 rows[3];
};

BlendedBones BlendBonesOf(Address skin, Address palette, uint bones, uint vertex) {
    Words words = Words(AddressAt(skin, vertex * 16u));
    const vec2 w01 = unpackHalf2x16(words.words[0]);
    const vec2 w23 = unpackHalf2x16(words.words[1]);
    const int b0 = bitfieldExtract(int(words.words[2]), 0, 16);
    const int b1 = bitfieldExtract(int(words.words[2]), 16, 16);
    const int b2 = bitfieldExtract(int(words.words[3]), 0, 16);
    const int b3 = bitfieldExtract(int(words.words[3]), 16, 16);
    Rows rows = Rows(palette);
    BlendedBones blended;
    for (uint r = 0u; r < 3u; r++) {
        blended.rows[r] =
            ((BoneRow(rows, bones, b0, r) * w01.x + BoneRow(rows, bones, b1, r) * w01.y) +
             BoneRow(rows, bones, b2, r) * w23.x) +
            BoneRow(rows, bones, b3, r) * w23.y;
    }
    return blended;
}

BlendedBones BlendBones(Address skin, Address palette, uint bones) {
    return BlendBonesOf(skin, palette, bones, VERTEX_INDEX);
}

// A position skinned by blended bones.
vec3 Skinned(BlendedBones blended, vec3 p) {
    vec3 skinned;
    for (uint r = 0u; r < 3u; r++) {
        const vec4 row = blended.rows[r];
        skinned[r] = ((row.w + row.x * p.x) + row.y * p.y) + row.z * p.z;
    }
    return skinned;
}

// A direction turned by blended bones: without the translation, keeping the bones' scale, which
// the game's vertex programs normalise away after the view matrix.
vec3 Turned(BlendedBones blended, vec3 d) {
    vec3 turned;
    for (uint r = 0u; r < 3u; r++) {
        turned[r] = dot(blended.rows[r].xyz, d);
    }
    return turned;
}

// A skinned position: the blend of four bones by their weights.
vec3 SkinPositionOf(vec3 p, Address skin, Address palette, uint bones, uint vertex) {
    return Skinned(BlendBonesOf(skin, palette, bones, vertex), p);
}

vec3 SkinPosition(vec3 p, Address skin, Address palette, uint bones) {
    return SkinPositionOf(p, skin, palette, bones, VERTEX_INDEX);
}

vec2 LoadTexcoord(Address vertices, uint stride, uint element) {
    const uint format = element >> 8;
    if (format == 0u) {
        return vec2(0.0);
    }
    Words words = Element(vertices, stride, element);
    if (format == FormatRg16Sint) {
        // The game's vertex shaders scale 16-bit integer texture coordinates by 1/1024.
        const uint word = words.words[0];
        return vec2(int(word << 16) >> 16, int(word) >> 16) / 1024.0;
    }
    if (format == FormatRg16Float) {
        return unpackHalf2x16(words.words[0]);
    }
    return uintBitsToFloat(uvec2(words.words[0], words.words[1]));
}

vec3 LoadNormalOf(Address vertices, uint stride, uint element, uint vertex) {
    return UnpackNormal(ElementOf(vertices, stride, element, vertex).words[0]);
}

vec3 LoadNormal(Address vertices, uint stride, uint element) {
    return LoadNormalOf(vertices, stride, element, VERTEX_INDEX);
}

vec4 LoadTangentOf(Address vertices, uint stride, uint element, uint vertex) {
    Words words = ElementOf(vertices, stride, element, vertex);
    return vec4(unpackHalf2x16(words.words[0]), unpackHalf2x16(words.words[1]));
}

vec4 LoadTangent(Address vertices, uint stride, uint element) {
    return LoadTangentOf(vertices, stride, element, VERTEX_INDEX);
}

vec4 LoadVertexColor(Address vertices, uint stride, uint element) {
    Words words = Element(vertices, stride, element);
    const uint format = element >> 8;
    if (format == FormatRgba8Unorm) {
        return unpackUnorm4x8(words.words[0]);
    }
    if (format == FormatRgba16Unorm) {
        return vec4(unpackUnorm2x16(words.words[0]), unpackUnorm2x16(words.words[1]));
    }
    return vec4(unpackHalf2x16(words.words[0]), unpackHalf2x16(words.words[1]));
}

// Bits of a world draw's stride, which the capture sets for a mesh of this layout: an RGB32 FLOAT
// position at 0, the packed normal at 12, then from 16 an RGBA8 UNORM colour if any, RG16 SINT
// texture coordinates and an RGBA16 FLOAT tangent if any.
const uint WholeVertexStride = 0x80000000u;
const uint WholeVertexColor = 0x40000000u;
const uint WholeVertexTangent = 0x20000000u;

// A vertex's elements: an absent normal or tangent is zero and an absent colour white.
struct WholeVertex {
    vec3 position;
    vec3 normal;
    vec4 tangent;
    vec2 texcoord;
    vec4 color;
};

// The vertex of a draw whose stride has WholeVertexStride, 16 bytes a load.
WholeVertex LoadWholeVertex(Address vertices, uint stride_bits) {
    Words words =
        Words(AddressAt(vertices, (VERTEX_INDEX & 0xffffu) * (stride_bits & VertexStrideMask)));
    const uvec4 low = uvec4(words.words[0], words.words[1], words.words[2], words.words[3]);
    const uvec4 high = uvec4(words.words[4], words.words[5], words.words[6], words.words[7]);
    const bool colored = (stride_bits & WholeVertexColor) != 0u;
    const uint texcoord = colored ? high.y : high.x;
    const uvec2 tangent = colored ? high.zw : high.yz;
    WholeVertex vertex;
    vertex.position = uintBitsToFloat(low.xyz);
    vertex.normal = UnpackNormal(low.w);
    vertex.tangent = (stride_bits & WholeVertexTangent) != 0u
                         ? vec4(unpackHalf2x16(tangent.x), unpackHalf2x16(tangent.y))
                         : vec4(0.0);
    vertex.texcoord = vec2(int(texcoord << 16) >> 16, int(texcoord) >> 16) / 1024.0;
    vertex.color = colored ? unpackUnorm4x8(high.x) : vec4(1.0);
    return vertex;
}

// A skinned direction: as SkinPosition, without the translation.
vec3 SkinDirectionOf(vec3 d, Address skin, Address palette, uint bones, uint vertex) {
    return Turned(BlendBonesOf(skin, palette, bones, vertex), d);
}

// The vertices blend.comp writes: the skinned position with two halves of the skinned tangent, then
// the skinned normal with the third and the tangent's w.
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer BlendedVertex {
    uvec4 values[2];
};

vec3 BlendedPosition(Address blended, uint vertex) {
    return uintBitsToFloat(BlendedVertex(AddressAt(blended, vertex * 32u)).values[0].xyz);
}

vec3 BlendedNormal(Address blended, uint vertex) {
    return uintBitsToFloat(BlendedVertex(AddressAt(blended, vertex * 32u)).values[1].xyz);
}

vec4 BlendedTangent(Address blended, uint vertex) {
    BlendedVertex values = BlendedVertex(AddressAt(blended, vertex * 32u));
    return vec4(unpackHalf2x16(values.values[0].w), unpackHalf2x16(values.values[1].w));
}
