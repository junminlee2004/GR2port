// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "graphics/gr2port/capture_boxes.h"

namespace Gr2Port::Capture {

bool ScaleAtMost(const float* m, float limit) {
    for (u32 axis = 0; axis < 3; axis++) {
        const float x = m[4 * axis];
        const float y = m[4 * axis + 1];
        const float z = m[4 * axis + 2];
        if (!(x * x + y * y + z * z <= limit * limit)) {
            return false;
        }
    }
    return true;
}

float BoxDistance(const float* m, const float* low, const float* high) {
    float distance = m[15];
    for (u32 k = 0; k < 3; k++) {
        distance += std::max(m[4 * k + 3] * low[k], m[4 * k + 3] * high[k]);
    }
    return std::isfinite(distance) ? distance : m[15];
}

Meshes::ChunkBox OwnBox(const Meshes::Mesh& mesh) {
    Meshes::ChunkBox box;
    std::memcpy(box.low, mesh.box_low, sizeof(box.low));
    std::memcpy(box.high, mesh.box_high, sizeof(box.high));
    return box;
}

CasterBox MeshBox(const Meshes::Mesh& mesh) {
    CasterBox box;
    for (u32 k = 0; k < 3; k++) {
        box.low[k] = mesh.box_low[k];
        box.high[k] = mesh.box_high[k];
        box.size[k] = std::max(std::abs(box.low[k]), std::abs(box.high[k]));
    }
    return box;
}

CasterBox SkinnedBox(const Meshes::Mesh& mesh, VAddr palette, u32 bones) {
    constexpr double Unbounded = std::numeric_limits<double>::infinity();
    const CasterBox unskinned = MeshBox(mesh);
    std::array<double, 3> middle;
    std::array<double, 3> reach;
    for (u32 k = 0; k < 3; k++) {
        middle[k] = 0.5 * (unskinned.low[k] + unskinned.high[k]);
        reach[k] = 0.5 * (unskinned.high[k] - unskinned.low[k]);
    }
    const auto* rows = reinterpret_cast<const float*>(palette);
    CasterBox box;
    for (u32 r = 0; r < 3; r++) {
        double least = 0.0;
        double most = 0.0;
        double size = 0.0;
        for (u32 bone = 0; bone < bones; bone++) {
            const float* row = rows + (bone * 3 + r) * 4;
            const double centre =
                row[0] * middle[0] + row[1] * middle[1] + row[2] * middle[2] + row[3];
            const double half = std::abs(double{row[0]}) * reach[0] +
                                std::abs(double{row[1]}) * reach[1] +
                                std::abs(double{row[2]}) * reach[2];
            const double terms = std::abs(double{row[0]}) * unskinned.size[0] +
                                 std::abs(double{row[1]}) * unskinned.size[1] +
                                 std::abs(double{row[2]}) * unskinned.size[2] +
                                 std::abs(double{row[3]});
            // A row, a box or a sum of weights that is not finite leaves no bounds.
            if (!std::isfinite(mesh.weight_sum * terms)) {
                box.low.fill(-Unbounded);
                box.high.fill(Unbounded);
                box.size.fill(Unbounded);
                return box;
            }
            least = std::min(least, centre - half);
            most = std::max(most, centre + half);
            size = std::max(size, terms);
        }
        box.low[r] = mesh.weight_sum * least;
        box.high[r] = mesh.weight_sum * most;
        box.size[r] = mesh.weight_sum * size;
    }
    return box;
}

u32 CascadesHolding(const CasterClips& clips, u32 mask, u32 table, const float* world,
                    const CasterBox& box, u32& within) {
    constexpr double Rounding = 0x1p-16;
    within = 0;
    if (world[3] != 0.0f || world[7] != 0.0f || world[11] != 0.0f || world[15] != 1.0f) {
        return mask;
    }
    // The box in world space, and the largest magnitudes of a world position's terms.
    std::array<double, 3> centre{};
    std::array<double, 3> half{};
    std::array<double, 3> magnitude{};
    for (u32 i = 0; i < 3; i++) {
        centre[i] = world[12 + i];
        magnitude[i] = std::abs(world[12 + i]);
        for (u32 k = 0; k < 3; k++) {
            const double entry = world[4 * k + i];
            const double middle = 0.5 * (box.low[k] + box.high[k]);
            const double reach = 0.5 * (box.high[k] - box.low[k]);
            centre[i] += entry * middle;
            half[i] += std::abs(entry) * reach;
            magnitude[i] += std::abs(entry) * box.size[k];
        }
    }
    for (u32 c = 0; c < Scene::Cascades; c++) {
        if ((mask >> c & 1) == 0) {
            continue;
        }
        const CasterClip& clip = clips[c * Scene::CasterTables + table];
        bool inside = true;
        for (u32 p = 0; p < clip.planes.size(); p++) {
            const std::array<double, 4>& plane = clip.planes[p];
            const std::array<double, 4>& sizes = clip.sizes[p / 2];
            const double middle =
                plane[0] * centre[0] + plane[1] * centre[1] + plane[2] * centre[2] + plane[3];
            const double reach = std::abs(plane[0]) * half[0] + std::abs(plane[1]) * half[1] +
                                 std::abs(plane[2]) * half[2];
            const double rounding = Rounding * (sizes[0] * magnitude[0] + sizes[1] * magnitude[1] +
                                                sizes[2] * magnitude[2] + sizes[3]);
            // A box without bounds compares false and stays.
            if (middle - reach > rounding) {
                mask &= ~(1u << c);
                inside = false;
                break;
            }
            inside = inside && middle + reach <= 0.0;
        }
        within |= (inside ? 1u : 0u) << c;
    }
    return mask;
}

} // namespace Gr2Port::Capture
