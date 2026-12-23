// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>

#include <fmt/format.h>

#include "common/logging/log.h"
#include "graphics/gr2port/game_memory.h"
#include "graphics/gr2port/mesh_data.h"
#include "graphics/gr2port/shape_layout.h"

namespace Gr2Port::Meshes {

namespace {

// SoftBody object: particle count +0x30.
constexpr u64 SoftBodyParticleCount = 0x30;
constexpr u32 ParticleBytes = 8;
constexpr u32 SemanticPosition = 0;
constexpr u32 SemanticNormal = 2;
constexpr u32 SemanticVertexColor = 3;
constexpr u32 SemanticTangent = 14;
// Index buffer object: MemBlock* at +0, index size flag at +0x18 (0 = 16-bit).
constexpr u64 IndexSizeFlag = 0x18;
// MemBlock: data address at +0, size at +8.
constexpr u64 BlockSize = 8;

// Vertex formats the shaders decode: RGB32 FLOAT, RGBA32 FLOAT, RGBA16 FLOAT.
constexpr bool PositionFormat(u32 format) {
    return format == 3 || format == 4 || format == 7;
}

// Texture coordinate formats the shaders decode: RG32 FLOAT, RG16 FLOAT, RG16 SINT.
constexpr bool TexcoordFormat(u32 format) {
    return format == 2 || format == 6 || format == 12;
}

// The normal is 10_11_11 FLOAT, the tangent RGBA16 FLOAT.
constexpr bool NormalFormat(u32 format) {
    return format == 20;
}

constexpr bool TangentFormat(u32 format) {
    return format == 7;
}

// Vertex colour formats the shaders decode: RGBA8 UNORM, RGBA16 UNORM, RGBA16 FLOAT.
constexpr bool VertexColorFormat(u32 format) {
    return format == 16 || format == 10 || format == 7;
}

constexpr u32 LoggedSkins = 4;
constexpr u32 LoggedVertexStreams = 12;

// The shape's cloth data, when it has some.
void ReadSoftBody(VAddr shape, Source& source) {
    const VAddr soft_body = Load<VAddr>(shape + ShapeSoftBody);
    if (soft_body == 0) {
        return;
    }
    const auto block = [soft_body](u64 object, VAddr& data, u32& bytes) {
        const VAddr memory = Load<VAddr>(soft_body + object);
        data = memory != 0 ? Load<VAddr>(memory) : 0;
        bytes = memory != 0 ? Load<u32>(memory + BlockSize) : 0;
    };
    block(ObjectParticles, source.particles, source.particle_bytes);
    block(ObjectConstraints, source.constraints, source.constraint_bytes);
    block(ObjectMap, source.particle_map, source.map_bytes);
    source.particle_count = Load<u32>(soft_body + SoftBodyParticleCount);
}

std::string DescribeElements(VAddr vb) {
    std::string elements;
    const u32 count = std::min<u32>(Load<u16>(vb + VertexElements), 16);
    for (u32 i = 0; i < count; i++) {
        const VAddr info = vb + VertexElementInfo + 4 * i;
        elements += fmt::format(" (format {} offset {} semantic {})", Load<u8>(info),
                                Load<u8>(info + 2), Load<u8>(info + 3));
    }
    return elements;
}

// Logs the elements of the first skin streams.
void LogSkin(VAddr shape, VAddr vb) {
    static u32 logged = 0;
    if (logged == LoggedSkins) {
        return;
    }
    logged++;
    LOG_INFO(Render_Vulkan, "GR2port: skin of mesh {:#x}: stride {},{}", shape,
             Load<u16>(vb + VertexStride), DescribeElements(vb));
}

// Logs the elements of the first vertex streams.
void LogVertices(VAddr shape, VAddr vb) {
    static u32 logged = 0;
    if (logged == LoggedVertexStreams) {
        return;
    }
    logged++;
    LOG_INFO(Render_Vulkan, "GR2port: vertices of mesh {:#x}: stride {},{}", shape,
             Load<u16>(vb + VertexStride), DescribeElements(vb));
}

// The element of a semantic, encoded as a position, when its format is one the shaders decode;
// else 0.
template <typename Accepted>
u32 ReadElement(VAddr vb, u32 semantic, Accepted accepted) {
    const u32 element = Load<u8>(vb + VertexSemanticElement + semantic);
    if (element >= Load<u16>(vb + VertexElements)) {
        return 0;
    }
    const u32 format = Load<u8>(vb + VertexElementInfo + 4 * element);
    const u32 offset = Load<u8>(vb + VertexElementInfo + 4 * element + 2);
    return accepted(format) && offset % 4 == 0 ? offset | format << 8 : 0;
}

// The texture coordinates: the two-component element of the lowest semantic after the position.
// Semantics follow each shader's inputs, so texture coordinates have no fixed one. skip passes
// over that many such elements.
u32 ReadTexcoord(VAddr vb, u32 skip = 0) {
    const u32 elements = std::min<u32>(Load<u16>(vb + VertexElements), 16);
    u32 texcoord = 0;
    u32 above = SemanticPosition;
    for (u32 pass = 0; pass <= skip; pass++) {
        texcoord = 0;
        u32 semantic = 16;
        for (u32 i = 0; i < elements; i++) {
            const VAddr info = vb + VertexElementInfo + 4 * i;
            const u32 format = Load<u8>(info);
            const u32 offset = Load<u8>(info + 2);
            const u32 element_semantic = Load<u8>(info + 3);
            if (element_semantic > above && element_semantic < semantic && TexcoordFormat(format) &&
                offset % 4 == 0) {
                texcoord = offset | format << 8;
                semantic = element_semantic;
            }
        }
        above = semantic;
    }
    return texcoord;
}

// The game's vertex format table: RGBA16 FLOAT.
constexpr u32 FormatRgba16Float = 7;

// A half float's value.
float FromHalf(u32 half) {
    const u32 sign = (half & 0x8000) << 16;
    const u32 exponent = half >> 10 & 0x1f;
    const u32 fraction = half & 0x3ff;
    if (exponent == 0) {
        // Zero or a subnormal.
        const float value = static_cast<float>(fraction) * 0x1p-24f;
        return sign != 0 ? -value : value;
    }
    const u32 wide = exponent == 0x1f ? 0xff : exponent + 112;
    return std::bit_cast<float>(sign | wide << 23 | fraction << 13);
}

} // namespace

bool ValidSoftBody(const Source& source, u32 vertex_count) {
    const u32 count = source.particle_count;
    const u32 constraint_count = source.constraint_bytes / 4;
    if (source.particles == 0 || source.constraints == 0 || source.particle_map == 0 ||
        count == 0 || u64{count} * ParticleBytes > source.particle_bytes ||
        u64{vertex_count} * 2 > source.map_bytes) {
        return false;
    }
    const auto* particles = reinterpret_cast<const u32*>(source.particles);
    for (u32 i = 0; i < count; i++) {
        const u32 anchor = particles[2 * i] & 0xffff;
        const u32 first = particles[2 * i] >> 16;
        const u32 links = particles[2 * i + 1] & 0xffff;
        if (anchor >= vertex_count || first + links > constraint_count) {
            return false;
        }
    }
    const auto* constraints = reinterpret_cast<const u32*>(source.constraints);
    for (u32 i = 0; i < constraint_count; i++) {
        if ((constraints[i] & 0xffff) >= count) {
            return false;
        }
    }
    const auto* map = reinterpret_cast<const u16*>(source.particle_map);
    return std::all_of(map, map + vertex_count, [count](u16 p) { return p < count; });
}

void SetBox(const Source& source, u32 vertex_count, Mesh& mesh) {
    constexpr float Unbounded = std::numeric_limits<float>::infinity();
    const u32 offset = source.position & 0xff;
    const bool halves = (source.position >> 8) == FormatRgba16Float;
    std::fill_n(mesh.box_low, 3, -Unbounded);
    std::fill_n(mesh.box_high, 3, Unbounded);
    if (vertex_count == 0 || offset + (halves ? 6 : 12) > source.stride) {
        return;
    }
    const u8* vertex = reinterpret_cast<const u8*>(source.vertices) + offset;
    if (halves) {
        // Halves order as their sign and magnitude do.
        std::array<s32, 3> low;
        std::array<s32, 3> high;
        low.fill(std::numeric_limits<s32>::max());
        high.fill(std::numeric_limits<s32>::min());
        for (u32 i = 0; i < vertex_count; i++, vertex += source.stride) {
            std::array<u16, 3> position;
            std::memcpy(position.data(), vertex, sizeof(position));
            for (u32 k = 0; k < 3; k++) {
                const s32 magnitude = position[k] & 0x7fff;
                const s32 key = (position[k] & 0x8000) != 0 ? -magnitude : magnitude;
                low[k] = std::min(low[k], key);
                high[k] = std::max(high[k], key);
            }
        }
        const auto value = [](s32 key) {
            return FromHalf(key < 0 ? 0x8000u | static_cast<u32>(-key) : static_cast<u32>(key));
        };
        for (u32 k = 0; k < 3; k++) {
            mesh.box_low[k] = value(low[k]);
            mesh.box_high[k] = value(high[k]);
        }
        return;
    }
    std::array<float, 3> low;
    std::array<float, 3> high;
    low.fill(Unbounded);
    high.fill(-Unbounded);
    for (u32 i = 0; i < vertex_count; i++, vertex += source.stride) {
        std::array<float, 3> position;
        std::memcpy(position.data(), vertex, sizeof(position));
        for (u32 k = 0; k < 3; k++) {
            low[k] = position[k] < low[k] ? position[k] : low[k];
            high[k] = position[k] > high[k] ? position[k] : high[k];
        }
    }
    std::copy(low.begin(), low.end(), mesh.box_low);
    std::copy(high.begin(), high.end(), mesh.box_high);
}

void WriteRounded(const Source& source, u32 vertex_count, const Mesh& mesh, u8* out) {
    Rounded rounded{};
    bool held = true;
    std::array<double, 3> scale{};
    for (u32 k = 0; k < 3; k++) {
        const float low = mesh.box_low[k];
        const float high = mesh.box_high[k];
        held = held && std::isfinite(low) && std::isfinite(high);
        // The step is rounded up, so that the box's high end is at most 65535 steps from its low.
        const float step = static_cast<float>((double{high} - double{low}) / 65535.0);
        rounded.low[k] = low;
        rounded.step[k] = std::nextafter(step, std::numeric_limits<float>::infinity());
        rounded.reach = std::max({rounded.reach, -low, high});
        scale[k] = 1.0 / double{rounded.step[k]};
    }
    const bool halves = (source.position >> 8) == FormatRgba16Float;
    const u8* vertex = reinterpret_cast<const u8*>(source.vertices) + (source.position & 0xff);
    u8* place = out + sizeof(Rounded);
    for (u32 i = 0; held && i < vertex_count; i++, vertex += source.stride) {
        std::array<float, 3> position;
        if (halves) {
            std::array<u16, 3> half;
            std::memcpy(half.data(), vertex, sizeof(half));
            for (u32 k = 0; k < 3; k++) {
                position[k] = FromHalf(half[k]);
            }
        } else {
            std::memcpy(position.data(), vertex, sizeof(position));
        }
        std::array<u16, 3> steps;
        for (u32 k = 0; k < 3; k++) {
            const double step = (double{position[k]} - double{rounded.low[k]}) * scale[k] + 0.5;
            held = held && step >= 0.0 && step < 65536.0;
            steps[k] = held ? static_cast<u16>(step) : 0;
        }
        std::memcpy(place, steps.data(), sizeof(steps));
        place += sizeof(steps);
    }
    if (!held) {
        rounded.reach = 0.0f;
    }
    std::memcpy(out, &rounded, sizeof(rounded));
}

void SetWeightSum(const Source& source, Mesh& mesh) {
    mesh.weight_sum = std::numeric_limits<double>::infinity();
    const u32 vertices = source.skin != 0 ? source.skin_bytes / SkinStride : 0;
    if (vertices == 0) {
        return;
    }
    const u8* record = reinterpret_cast<const u8*>(source.skin);
    double greatest = 0.0;
    for (u32 i = 0; i < vertices; i++, record += SkinStride) {
        std::array<u16, 4> weights;
        std::memcpy(weights.data(), record, sizeof(weights));
        // Four halves add up exactly in a double.
        double sum = 0.0;
        for (const u16 weight : weights) {
            const float value = FromHalf(weight);
            // A NaN fails the test too.
            if (!(value >= 0.0f)) {
                return;
            }
            sum += value;
        }
        greatest = std::max(greatest, sum);
    }
    mesh.weight_sum = greatest;
}

std::unique_ptr<ChunkBox[]> BuildChunks(const Source& source, const Mesh& mesh, u32& chunks) {
    chunks = 0;
    const u32 indices = source.index_bytes / 2;
    const auto finite = [](float value) { return std::isfinite(value); };
    if (indices <= ChunkIndices || !std::all_of(mesh.box_low, mesh.box_low + 3, finite) ||
        !std::all_of(mesh.box_high, mesh.box_high + 3, finite)) {
        return nullptr;
    }
    const u32 count = (indices + ChunkIndices - 1) / ChunkIndices;
    const bool halves = (source.position >> 8) == FormatRgba16Float;
    const auto* index = reinterpret_cast<const u16*>(source.indices);
    const u8* positions = reinterpret_cast<const u8*>(source.vertices) + (source.position & 0xff);
    std::vector<ChunkBox> leaves(count);
    for (u32 chunk = 0; chunk < count; chunk++) {
        const u32 end = std::min(indices, (chunk + 1) * ChunkIndices);
        ChunkBox& box = leaves[chunk];
        if (halves) {
            // Halves order as their sign and magnitude do.
            std::array<s32, 3> low;
            std::array<s32, 3> high;
            low.fill(std::numeric_limits<s32>::max());
            high.fill(std::numeric_limits<s32>::min());
            for (u32 i = chunk * ChunkIndices; i < end; i++) {
                std::array<u16, 3> position;
                std::memcpy(position.data(), positions + u64{index[i]} * source.stride,
                            sizeof(position));
                for (u32 k = 0; k < 3; k++) {
                    const s32 magnitude = position[k] & 0x7fff;
                    const s32 key = (position[k] & 0x8000) != 0 ? -magnitude : magnitude;
                    low[k] = std::min(low[k], key);
                    high[k] = std::max(high[k], key);
                }
            }
            const auto value = [](s32 key) {
                return FromHalf(key < 0 ? 0x8000u | static_cast<u32>(-key) : static_cast<u32>(key));
            };
            for (u32 k = 0; k < 3; k++) {
                box.low[k] = value(low[k]);
                box.high[k] = value(high[k]);
            }
            continue;
        }
        std::fill_n(box.low, 3, std::numeric_limits<float>::infinity());
        std::fill_n(box.high, 3, -std::numeric_limits<float>::infinity());
        for (u32 i = chunk * ChunkIndices; i < end; i++) {
            std::array<float, 3> position;
            std::memcpy(position.data(), positions + u64{index[i]} * source.stride,
                        sizeof(position));
            for (u32 k = 0; k < 3; k++) {
                box.low[k] = position[k] < box.low[k] ? position[k] : box.low[k];
                box.high[k] = position[k] > box.high[k] ? position[k] : box.high[k];
            }
        }
    }
    auto tree = std::make_unique<ChunkBox[]>(2 * count - 1);
    const auto build = [&](const auto& self, u32 node, u32 low, u32 high) -> void {
        if (high - low == 1) {
            tree[node] = leaves[low];
            return;
        }
        const u32 middle = (low + high) / 2;
        const u32 second = node + 2 * (middle - low);
        self(self, node + 1, low, middle);
        self(self, second, middle, high);
        for (u32 k = 0; k < 3; k++) {
            tree[node].low[k] = std::min(tree[node + 1].low[k], tree[second].low[k]);
            tree[node].high[k] = std::max(tree[node + 1].high[k], tree[second].high[k]);
        }
    };
    build(build, 0, 0, count);
    chunks = count;
    return tree;
}

bool ReadShape(VAddr shape, Source& source) {
    const VAddr vb = shape + ShapeVertexBuffer;
    const VAddr vb_block = Load<VAddr>(vb);
    const VAddr ib = shape + ShapeIndexBuffer;
    const VAddr ib_block = Load<VAddr>(ib);
    const bool indexed = ib_block != 0 && Load<VAddr>(ib_block) != 0;
    if (vb_block == 0 || (indexed && Load<u32>(ib + IndexSizeFlag) != 0)) {
        return false;
    }
    const u32 element = Load<u8>(vb + VertexSemanticElement + SemanticPosition);
    if (element >= Load<u16>(vb + VertexElements)) {
        return false;
    }
    const u32 format = Load<u8>(vb + VertexElementInfo + 4 * element);
    const u32 offset = Load<u8>(vb + VertexElementInfo + 4 * element + 2);
    source = {
        .vertices = Load<VAddr>(vb_block),
        .vertex_bytes = Load<u32>(vb_block + BlockSize),
        .indices = indexed ? Load<VAddr>(ib_block) : 0,
        .index_bytes = indexed ? Load<u32>(ib_block + BlockSize) : 0,
        .stride = Load<u16>(vb + VertexStride),
        .position = offset | format << 8,
        .texcoord = ReadTexcoord(vb),
        .texcoord1 = ReadTexcoord(vb, 1),
        .normal = ReadElement(vb, SemanticNormal, NormalFormat),
        .tangent = ReadElement(vb, SemanticTangent, TangentFormat),
        .vertex_color = ReadElement(vb, SemanticVertexColor, VertexColorFormat),
    };
    LogVertices(shape, vb);
    const VAddr skin = Load<VAddr>(shape + ShapeSkin);
    if (skin != 0) {
        const VAddr skin_vb = skin + SkinVertexBuffer;
        const VAddr skin_block = Load<VAddr>(skin_vb);
        LogSkin(shape, skin_vb);
        if (skin_block == 0 || Load<u16>(skin_vb + VertexStride) != SkinStride) {
            return false;
        }
        source.skin = Load<VAddr>(skin_block);
        source.skin_bytes = Load<u32>(skin_block + BlockSize);
        if (source.skin == 0) {
            return false;
        }
    }
    ReadSoftBody(shape, source);
    return source.vertices != 0 && source.vertex_bytes != 0 &&
           (!indexed || source.index_bytes >= 2) && PositionFormat(format) &&
           source.stride % 4 == 0 && offset % 4 == 0;
}

ShadowCopy BuildShadowCopy(const Source& source, u32 vertex_count) {
    constexpr u32 FewestTriangles = 64;
    constexpr u32 TrianglesPerChunk = ChunkIndices / 3;
    ShadowCopy copy;
    const u32 index_count = source.index_bytes / 2;
    const u32 offset = source.position & 0xff;
    const bool halves = (source.position >> 8) == FormatRgba16Float;
    if (source.skin != 0 || source.particles != 0 || index_count < 3 * FewestTriangles ||
        index_count % 3 != 0 || vertex_count == 0 || vertex_count > 0x10000 ||
        offset + (halves ? 6 : 12) > source.stride) {
        return copy;
    }
    // The first vertex of each cell, by an open-addressed table of the cells' coordinates.
    const u32 slots = std::bit_ceil(2 * vertex_count);
    constexpr u64 Empty = ~0ull;
    std::vector<u64> cells(slots, Empty);
    std::vector<u16> firsts(slots);
    std::vector<u16> taken(vertex_count);
    const u8* vertex = reinterpret_cast<const u8*>(source.vertices) + offset;
    for (u32 v = 0; v < vertex_count; v++, vertex += source.stride) {
        std::array<float, 3> position;
        if (halves) {
            std::array<u16, 3> bits;
            std::memcpy(bits.data(), vertex, sizeof(bits));
            for (u32 k = 0; k < 3; k++) {
                position[k] = FromHalf(bits[k]);
            }
        } else {
            std::memcpy(position.data(), vertex, sizeof(position));
        }
        u64 cell = 0;
        bool placed = true;
        for (u32 k = 0; k < 3; k++) {
            const float scaled = std::floor(position[k] / ShadowCell);
            // A vertex past a million cells, or not a number, keeps its place.
            if (!(std::abs(scaled) < float{1 << 20})) {
                placed = false;
                break;
            }
            cell = cell << 21 | (static_cast<u64>(static_cast<s64>(scaled) + (1 << 20)) & 0x1fffff);
        }
        if (!placed) {
            taken[v] = static_cast<u16>(v);
            continue;
        }
        u32 slot = static_cast<u32>((cell * 0x9e3779b97f4a7c15ull) >> 32) & (slots - 1);
        while (cells[slot] != Empty && cells[slot] != cell) {
            slot = (slot + 1) & (slots - 1);
        }
        if (cells[slot] == Empty) {
            cells[slot] = cell;
            firsts[slot] = static_cast<u16>(v);
        }
        taken[v] = firsts[slot];
    }
    const auto* indices = reinterpret_cast<const u16*>(source.indices);
    const u32 triangles = index_count / 3;
    const u32 chunks = (index_count + ChunkIndices - 1) / ChunkIndices;
    copy.chunks = std::make_unique<ShadowChunk[]>(chunks + 1);
    copy.indices.reserve(index_count);
    for (u32 t = 0; t < triangles; t++) {
        ShadowChunk& chunk = copy.chunks[t / TrianglesPerChunk];
        if (t % TrianglesPerChunk == 0) {
            chunk = {.before = static_cast<u32>(copy.indices.size()), .kept = {}};
        }
        std::array<u16, 3> corners;
        for (u32 k = 0; k < 3; k++) {
            const u16 index = indices[3 * t + k];
            if (index >= vertex_count) {
                return {};
            }
            corners[k] = taken[index];
        }
        if (corners[0] != corners[1] && corners[1] != corners[2] && corners[0] != corners[2]) {
            copy.indices.insert(copy.indices.end(), corners.begin(), corners.end());
            const u32 within = t % TrianglesPerChunk;
            chunk.kept[within / 32] |= 1u << (within % 32);
        }
    }
    copy.chunks[chunks] = {.before = static_cast<u32>(copy.indices.size()), .kept = {}};
    if (8 * copy.indices.size() > 7ull * index_count) {
        return {};
    }
    return copy;
}

u32 ShadowIndex(const Mesh& mesh, u32 index) {
    constexpr u32 TrianglesPerChunk = ChunkIndices / 3;
    // The mesh's two ends need no chunk record, which a caster of the whole mesh would read cold.
    if (index == 0 || index == mesh.indices) {
        return index == 0 ? 0 : mesh.shadow_indices;
    }
    const u32 triangle = index / 3;
    const ShadowChunk& chunk = mesh.shadow_chunks[triangle / TrianglesPerChunk];
    const u32 within = triangle % TrianglesPerChunk;
    u32 kept = 0;
    for (u32 word = 0; word < within / 32; word++) {
        kept += std::popcount(chunk.kept[word]);
    }
    if (within % 32 != 0) {
        kept += std::popcount(chunk.kept[within / 32] & ((1u << (within % 32)) - 1));
    }
    return chunk.before + 3 * kept;
}

} // namespace Gr2Port::Meshes
