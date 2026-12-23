// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>

#include "common/types.h"
#include "graphics/gr2port/meshes.h"
#include "graphics/gr2port/scene.h"

// The capture's boxes and their tests against the side planes of the shadow cascades.
namespace Gr2Port::Capture {

/// A box around a caster's positions before its world matrix, and the largest magnitudes the
/// terms of each coordinate take.
struct CasterBox {
    std::array<double, 3> low;
    std::array<double, 3> high;
    std::array<double, 3> size;
};

/// A cascade's side planes for a caster table, over a world position: x - w, -x - w, y - w and
/// -y - w, each above 0 outside. sizes holds the magnitudes of their terms, for x and for y.
struct CasterClip {
    std::array<std::array<double, 4>, 4> planes;
    std::array<std::array<double, 4>, 2> sizes;
};

/// The planes of every cascade and caster table.
using CasterClips = std::array<CasterClip, Scene::Cascades * Scene::CasterTables>;

/// Whether the column-major matrix m scales each of the three axes by at most limit.
bool ScaleAtMost(const float* m, float limit);

/// The greatest clip w of a box under the column-major matrix m: the view distance of its farthest
/// corner. The distance of the model's origin for a box without bounds.
float BoxDistance(const float* m, const float* low, const float* high);

/// A mesh's own box as a node of its chunk tree. Where the tree's first node holds the same box,
/// the walks read this copy, which is in the mesh's record, and the tree only below its first node.
Meshes::ChunkBox OwnBox(const Meshes::Mesh& mesh);

/// The box of a mesh's own positions.
CasterBox MeshBox(const Meshes::Mesh& mesh);

/// The box of a caster the shader skins: for each coordinate, the least and the greatest value
/// that a bone of the palette, or 0 for one past it, gives over the mesh's box, times the mesh's
/// greatest sum of weights. No weight is below 0 (Mesh::weight_sum).
CasterBox SkinnedBox(const Meshes::Mesh& mesh, VAddr palette, u32 bones);

/// The cascades of mask, without those where box is past a side plane by more than 16 times the
/// shader's float rounding, 2^-20 of its terms' magnitudes. The shader clamps depth: no test.
/// within gets the cascades that hold the whole box.
u32 CascadesHolding(const CasterClips& clips, u32 mask, u32 table, const float* world,
                    const CasterBox& box, u32& within);

} // namespace Gr2Port::Capture
