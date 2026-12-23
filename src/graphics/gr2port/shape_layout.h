// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"

// The game's mesh shapes and vertex buffer objects.
namespace Gr2Port {

// Shape: its vertex and index buffer objects, and pointers to its skin and SoftBody objects.
inline constexpr u64 ShapeVertexBuffer = 0x60;
inline constexpr u64 ShapeIndexBuffer = 0x188;
inline constexpr u64 ShapeSkin = 0x1a8;
inline constexpr u64 ShapeSoftBody = 0x1b0;
// Skin object: the vertex buffer object of the skin stream.
inline constexpr u64 SkinVertexBuffer = 0x68;
// SoftBody object: the buffer objects of its particles, constraints and vertex to particle map,
// each a MemBlock* then a V#.
inline constexpr u64 ObjectParticles = 0x88;
inline constexpr u64 ObjectConstraints = 0xa0;
inline constexpr u64 ObjectMap = 0xb8;
// Vertex buffer object: MemBlock* at +0, stride, element count, vertex count, the element of each
// semantic, and the elements {format, stride, offset, semantic}, a byte each.
inline constexpr u64 VertexStride = 0x18;
inline constexpr u64 VertexElements = 0x1c;
inline constexpr u64 VertexCount = 0x20;
inline constexpr u64 VertexSemanticElement = 0x24;
inline constexpr u64 VertexElementInfo = 0x34;

} // namespace Gr2Port
