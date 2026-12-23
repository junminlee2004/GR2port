// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <vector>

#include "graphics/gr2port/meshes.h"

// What the renderer keeps of a mesh shape, worked out from the shape's streams in the game's
// memory: its box, its chunks, its rounded positions and its simpler copy.
namespace Gr2Port::Meshes {

/// The bytes of a vertex in a skin stream.
inline constexpr u32 SkinStride = 16;

/// A shape's streams in the game's memory, its elements encoded as Mesh's.
struct Source {
    VAddr vertices;
    u32 vertex_bytes;
    VAddr indices;
    u32 index_bytes;
    u32 stride;
    u32 position;
    u32 texcoord;
    u32 texcoord1;
    u32 normal;
    u32 tangent;
    u32 vertex_color;
    VAddr skin = 0;
    u32 skin_bytes = 0;
    VAddr particles = 0;
    u32 particle_bytes = 0;
    VAddr constraints = 0;
    u32 constraint_bytes = 0;
    VAddr particle_map = 0;
    u32 map_bytes = 0;
    u32 particle_count = 0;
};

/// Reads a shape's streams; false when the shaders cannot draw it. A shape without indices, as the
/// game's Branch shapes, which it draws as patches of their vertices, gets no indices.
bool ReadShape(VAddr shape, Source& source);

/// Whether the shaders can run the cloth data without reading past it: each anchor names a vertex,
/// each constraint range lies in the constraints, and constraints and map entries name particles.
bool ValidSoftBody(const Source& source, u32 vertex_count);

/// Sets mesh's box around the positions LoadPosition of vertex.glsl reads from the shape's vertex
/// data, which every index names. A NaN is no bound of a float position and, with a half
/// position, leaves the box without that bound.
void SetBox(const Source& source, u32 vertex_count, Mesh& mesh);

/// Writes the shape's rounded positions (Meshes::RoundedOffset) to out, for the box SetBox made. An
/// infinite position leaves the box without a bound, and a NaN is in no box.
void WriteRounded(const Source& source, u32 vertex_count, const Mesh& mesh, u8* out);

/// Sets Mesh::weight_sum, for the box of a caster the shader skins.
void SetWeightSum(const Source& source, Mesh& mesh);

/// The tree of boxes around the positions that each chunk of a shape's indices names, for
/// Mesh::chunk_tree, and the chunks. None for a shape whose mesh has no box, or with one chunk.
std::unique_ptr<ChunkBox[]> BuildChunks(const Source& source, const Mesh& mesh, u32& chunks);

/// A static mesh's simpler copy (Mesh::shadow_chunks): each vertex becomes the first in its cell of
/// a grid of ShadowCell, and triangles with two corners in one cell drop out. None for a mesh it
/// would not shorten by an eighth, or with an index past its vertices.
struct ShadowCopy {
    std::vector<u16> indices;
    std::unique_ptr<ShadowChunk[]> chunks;
};

ShadowCopy BuildShadowCopy(const Source& source, u32 vertex_count);

} // namespace Gr2Port::Meshes
