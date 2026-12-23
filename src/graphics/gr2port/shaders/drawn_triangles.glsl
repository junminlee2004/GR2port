// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the programs that leave out the triangles that draw nothing share: drawn_triangles.comp
// lists the triangles each piece keeps, drawn_places.comp adds up the pieces' counts, and
// drawn_indices.comp writes the kept triangles' indices.

#include "address.glsl"

// As merged_draws.cpp's Piece: up to 2048 triangles of a draw, from an index of the meshes' index
// buffer on. record is the draw's record's place in its window of 65536 records, and list_place
// where the piece's triangles start in the list of the triangles kept.
struct Piece {
    uint first_index;
    uint triangles;
    uint record;
    uint window;
    // 1 when back faces draw nothing.
    uint culled;
    uint list_place;
    // Where the draw's mesh's rounded positions start, in bytes from its vertices; 0 keeps all the
    // triangles.
    uint rounded;
};

layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer Pieces {
    Piece pieces[];
};

// The triangles kept, as their numbers in their piece.
layout(buffer_reference, std430, buffer_reference_align = 4) buffer KeptTriangles {
    uint triangles[];
};

// The triangles each piece keeps, and after drawn_places.comp, those of the pieces before it, with
// the sum of all after the last.
layout(buffer_reference, std430, buffer_reference_align = 4) coherent buffer Places {
    uint places[];
};

layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer MeshIndices {
    uint words[];
};

// The vertices of the triangle whose indices start at index first of the meshes' 16-bit indices.
uvec3 TriangleAt(MeshIndices indices, uint first) {
    const uint a = indices.words[first >> 1];
    const uint b = indices.words[(first >> 1) + 1u];
    return (first & 1u) != 0u ? uvec3(a >> 16, b & 0xffffu, b >> 16)
                              : uvec3(a & 0xffffu, a >> 16, b & 0xffffu);
}
