// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the UI's vertex programs read: the draw's block, the vertex through the draw's indices when
// it has them, and the vertex's attributes as the game's buffer loads give them.

#include "ui_matrix.glsl"

layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer UiWords {
    uint words[];
};

layout(location = 15) flat out uint draw_index;

#ifdef MERGED
// One draw of a whole run (Scene::UiRun::indices): an index holds the draw's number over the
// vertex's place in the draw.
uint DrawNumber() {
    return uint(gl_VertexIndex) >> 16;
}
uint Place() {
    return uint(gl_VertexIndex) & 0xffffu;
}
#else
uint DrawNumber() {
    return uint(gl_BaseInstance);
}
uint Place() {
    return uint(gl_VertexIndex);
}
#endif

// The draw's block, which the pixel program reads too.
UiDraw Draw() {
    draw_index = DrawNumber();
    return UiDraw(AddressAt(draws_address, draw_index, DrawBytes));
}

UiConstants VertexConstants(UiDraw draw) {
    return UiConstants(draw.vertex_constants);
}

// What the sprite pixel program needs of the draw, so that its pixels load no block: the first
// texture; its sampler, with bit 31 set for a blanked block and bit 30 for a draw that adds; and
// the first three pixel constants, 0 for a blanked block. Constants come in whole rows of 16 bytes.
layout(location = 13) flat out uvec2 sprite_texture;
layout(location = 14) flat out uvec3 sprite_constants;

void SpriteValues(UiDraw draw) {
    const bool blanked = IsNull(draw.pixel_constants);
    sprite_texture =
        uvec2(draw.draw_textures[0], draw.draw_samplers[0] | (blanked ? SpriteBlanked : 0u) |
                                         ((draw.flags & DrawAdds) != 0u ? SpriteAdds : 0u));
    sprite_constants = uvec3(0u);
    if (!blanked) {
        UiWords constants = UiWords(draw.pixel_constants);
        sprite_constants = uvec3(constants.words[0], constants.words[1], constants.words[2]);
    }
}

// Four constants from the first.
vec4 ConstantVec4(UiConstants constants, uint first) {
    return vec4(constants.constants[first], constants.constants[first + 1u],
                constants.constants[first + 2u], constants.constants[first + 3u]);
}

// The vertex at a place in the draw: the place, or the draw's 16-bit or 32-bit index there.
uint VertexAt(UiDraw draw, uint place) {
    if (IsNull(draw.indices)) {
        return place;
    }
    UiWords indices = UiWords(draw.indices);
    const uint at = draw.first_index + place;
    if (draw.index_bits == 32u) {
        return indices.words[at];
    }
    return indices.words[at >> 1] >> ((at & 1u) * 16u) & 0xffffu;
}

uint Vertex(UiDraw draw) {
    return VertexAt(draw, Place());
}

// The places in the draw of a triangle's corners: a list's triangle t is 3t, 3t + 1 and 3t + 2, and
// a strip's is t, t + 1 + t % 2 and t + 2 - t % 2.
uvec3 TrianglePlaces(uint triangle) {
    const uint odd = triangle & 1u;
    return strip != 0u ? uvec3(triangle, triangle + 1u + odd, triangle + 2u - odd)
                       : 3u * triangle + uvec3(0u, 1u, 2u);
}

// A component as a destination select of the attribute's format picks it: 0, 1 or a loaded one.
uint Select(uint select, uvec4 loaded, uint one) {
    return select >= 4u ? loaded[select - 4u] : (select == 1u ? one : 0u);
}

// The vertex's attribute in a slot, as 32-bit words. Data formats 14, 13, 11 and 4 load four to one
// words, 10 four bytes and 12 four 16-bit numbers, which number format 0 normalizes. A component
// left out is 0, and 1 for the fourth.
uvec4 AttributeWords(UiDraw draw, uint slot, uint vertex) {
    const UiAttribute source = draw.attributes[slot];
    const uint data_format = bitfieldExtract(source.format, 15, 4);
    const uint number_format = bitfieldExtract(source.format, 12, 3);
    // The stride's high 16 bits hold the vertices copied; a vertex past them reads 0, as the
    // game's fetch past its buffer gives. 0 leaves them unbounded.
    const uint copied = source.stride >> 16;
    const bool inside = copied == 0u || vertex < copied;
    UiWords data =
        UiWords(AddressAt(source.address, inside ? vertex : 0u, source.stride & 0xffffu));
    const uint one = number_format == 7u || number_format == 0u ? floatBitsToUint(1.0) : 1u;
    uvec4 loaded = uvec4(0u, 0u, 0u, one);
    if (data_format == 14u) {
        loaded = uvec4(data.words[0], data.words[1], data.words[2], data.words[3]);
    } else if (data_format == 13u) {
        loaded.xyz = uvec3(data.words[0], data.words[1], data.words[2]);
    } else if (data_format == 11u) {
        loaded.xy = uvec2(data.words[0], data.words[1]);
    } else if (data_format == 4u) {
        loaded.x = data.words[0];
    } else if (data_format == 10u) {
        const uvec4 bytes = uvec4(data.words[0]) >> uvec4(0u, 8u, 16u, 24u) & 255u;
        loaded = number_format == 0u ? floatBitsToUint(vec4(bytes) / 255.0) : bytes;
    } else if (data_format == 12u) {
        const uvec4 shorts = uvec4(data.words[0] & 0xffffu, data.words[0] >> 16,
                                   data.words[1] & 0xffffu, data.words[1] >> 16);
        loaded = number_format == 0u ? floatBitsToUint(vec4(shorts) / 65535.0) : shorts;
    }
    loaded = inside ? loaded : uvec4(0u);
    const uvec4 selects = uvec4(source.format) >> uvec4(0u, 3u, 6u, 9u) & 7u;
    return uvec4(Select(selects.x, loaded, one), Select(selects.y, loaded, one),
                 Select(selects.z, loaded, one), Select(selects.w, loaded, one));
}

vec4 Attribute(UiDraw draw, uint slot, uint vertex) {
    return uintBitsToFloat(AttributeWords(draw, slot, vertex));
}

// A position in the viewport's -1 to 1 range in the target's, and back.
vec2 ToTarget(vec2 at) {
    return (viewport.xy + (at * 0.5 + 0.5) * viewport.zw) / target_size * 2.0 - 1.0;
}
vec2 FromTarget(vec2 at) {
    return ((at * 0.5 + 0.5) * target_size - viewport.xy) / viewport.zw * 2.0 - 1.0;
}
