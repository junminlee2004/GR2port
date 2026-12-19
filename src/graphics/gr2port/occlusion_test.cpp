// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <vector>

#include "common/logging/log.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/capture_math.h"
#include "graphics/gr2port/field_of_view.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/occlusion_test.h"
#include "graphics/gr2port/settings.h"

namespace Gr2Port::OcclusionTest {

namespace {

using Capture::Load;

// FUN_013f75f0(system, jobs) builds the grid of a view: with jobs, one clears six raster buffers,
// six rasterize every sixth occluder triangle into one each, four merge them into the first, and
// four reduce it to the grid. Without jobs it does the same itself.
constexpr Hooks::Entry Build{0x13f75f0, 6, Hooks::FramePrologue};
// FUN_017b8c30(jobs, index), the job that rasterizes a buffer's triangles.
constexpr Hooks::Entry Rasterize{0x17b8c30, 6, Hooks::FramePrologue};
// The job that merges the buffers' nearest depths, a quarter of the rows each: movsxd rax,
// [rdi + 8]; test rax, rax.
constexpr Hooks::Entry Merge{0x17b8e10, 7, {0x48, 0x63, 0x47, 0x08, 0x48, 0x85, 0xc0}};
// The job that reduces the first buffer's rows into the grid: push rbp; push r15; push r14.
constexpr Hooks::Entry Reduce{0x17b8e90, 5, {0x55, 0x41, 0x57, 0x41, 0x56}};
// FUN_013f80d0(system, node), which tests a model's node against the grid, and its children
// through itself.
constexpr Hooks::Entry Test{0x13f80d0, 6, Hooks::FramePrologue};

// FUN_013f5ee0(polygon, count, vertices, outcodes, testing) clips a polygon of clip-space vertices
// and maps it onto the polygon's grid: 0 when some of it is left. FUN_013f6870(polygon, buffer,
// mode) then keeps its nearest depth in a buffer (mode 0) or tests it against one: 2 when it is
// behind at every cell, 1 when in front at every cell (mode 2 only), else 0.
constexpr VAddr Clip = 0x13f5ee0;
constexpr VAddr Raster = 0x13f6870;
// The six faces of a box as four corner indices each, DAT_018b4d80.
constexpr VAddr BoxFaces = 0x18b4d80;

// The system: its raster buffers from its start, its grid, its world-to-clip matrix, row-vector
// (clip = (x, y, z, 1) * matrix), the two terms of the reduce's depth, the eye, its occluders'
// triangle index count and the view, which picks a node's hidden byte.
constexpr u64 SystemGrid = 0x36000;
constexpr u64 SystemClip = 0xccb00;
constexpr u64 SystemDepthOffset = 0xccb68;
constexpr u64 SystemDepthScale = 0xccb78;
constexpr u64 SystemEye = 0xccb80;
constexpr u64 SystemIndices = 0xccba4;
constexpr u64 SystemView = 0xccba8;
// The game's grid in cells, and its raster buffers in cells and bytes.
constexpr s32 GridWidth = 64;
constexpr s32 GridHeight = 36;
constexpr u32 RasterCount = 6;
constexpr u64 RasterBytes = 0x9000;
constexpr u32 ReduceJobs = 4;

// A node: two flags and a weight that leave it untested unless both are 0 and the weight above 0,
// its hidden byte for each view (6 when hidden), its children and its box, centre and half extents.
constexpr u64 NodeExcluded = 0x8c;
constexpr u64 NodeUntested = 0xa5;
constexpr u64 NodeHidden = 0xa6;
constexpr u64 NodeChildList = 0xb0;
constexpr u64 NodeChildren = 0x108;
constexpr u64 NodeChildOffset = 0x110;
constexpr u64 NodeCentre = 0x1d0;
constexpr u64 NodeHalf = 0x1e0;
constexpr u64 NodeWeight = 0x230;
constexpr u64 ChildBytes = 0x18;
constexpr u8 Hidden = 6;

// The clipper's polygon: the grid in cells, the clipped vertices, and the map from clip space
// onto the grid, cell = ndc * scale + offset.
struct alignas(16) Polygon {
    s32 width;
    s32 height;
    float vertices[12][4];
    s32 count;
    s32 edges[3];
    u32 padding[2];
    float scale[4];
    float offset[4];
};
static_assert(offsetof(Polygon, count) == 0xc8 && offsetof(Polygon, scale) == 0xe0 &&
              sizeof(Polygon) == 0x100);

// A rasterize job: the system, its buffer and its size, the triangles' indices, and the first,
// the step and the end of its index run.
struct RasterJob {
    VAddr system;
    VAddr buffer;
    s32 width;
    s32 height;
    VAddr indices;
    s32 end;
    s32 first;
    s32 step;
    s32 padding;
};
static_assert(sizeof(RasterJob) == 0x30);

// A reduce job: the system and its grid's rows.
struct ReduceJob {
    VAddr system;
    s32 first;
    s32 rows;
};
static_assert(sizeof(ReduceJob) == 0x10);

using BuildFunction = void PS4_SYSV_ABI (*)(VAddr system, VAddr jobs);
using JobFunction = void PS4_SYSV_ABI (*)(VAddr jobs, s32 index);
using TestFunction = void PS4_SYSV_ABI (*)(VAddr system, VAddr node);
using ClipFunction = s32 PS4_SYSV_ABI (*)(Polygon* polygon, s32 count, const float* vertices,
                                          const u8* outcodes, s32 testing);
using RasterFunction = u8 PS4_SYSV_ABI (*)(Polygon* polygon, float* buffer, s32 mode);

JobFunction g_rasterize = nullptr;
JobFunction g_merge = nullptr;
JobFunction g_reduce = nullptr;
TestFunction g_test = nullptr;
ClipFunction g_clip = nullptr;
RasterFunction g_raster = nullptr;
std::array<std::array<s32, 4>, 6> g_box_faces{};
// How many times finer Far Environment detail above the game's own makes the grid's cells, as it
// keeps areas' models farther, and so smaller, than the game tests.
float g_far_scale = 1.0f;

// The finer grid of a view wider than the game's own, which keeps each cell's angle at the game's,
// or of farther areas than its own: its rasters, two cells across and down for each of its own as
// in the game's, and its cells.
// The build of the system in fine writes it before that build's jobs and tests read it.
struct FineGrid {
    s32 width = GridWidth;
    s32 height = GridHeight;
    std::vector<float> rasters;
    std::vector<float> cells;
};
FineGrid g_fine;
std::atomic<VAddr> g_fine_system{0};

// How many times finer than the game's the grid's cells are for the view of the system's matrix:
// the field of view's tangent over the game's own, times the farther areas' scale.
float FineScale(VAddr system) {
    float scale = 1.0f;
    const float wider = FieldOfView::Scale();
    if (wider > 1.0f) {
        // The matrix's y column is the view's up axis over the tangent of half the field of view,
        // the vertical one, which the settings' percentage scales.
        const auto* m = reinterpret_cast<const float*>(system + SystemClip);
        const float tangent = 1.0f / std::sqrt(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]);
        const float wide = tangent / std::tan(std::atan(tangent) / wider);
        scale = std::isfinite(wide) ? std::max(wide, 1.0f) : 1.0f;
    }
    return scale * g_far_scale;
}

void PS4_SYSV_ABI OnBuild(u32, const Hooks::Registers* registers, u64) {
    const VAddr system = registers->rdi;
    const float scale = registers->rsi != 0 ? FineScale(system) : 1.0f;
    if (!(scale > 1.0f)) {
        g_fine_system.store(0, std::memory_order_relaxed);
        return;
    }
    g_fine.width = static_cast<s32>(std::lround(GridWidth * scale));
    g_fine.height = static_cast<s32>(std::lround(GridHeight * scale));
    const size_t cells = static_cast<size_t>(g_fine.width) * g_fine.height;
    g_fine.rasters.resize(RasterCount * 4 * cells);
    g_fine.cells.resize(cells);
    g_fine_system.store(system, std::memory_order_release);
}

bool Fine(VAddr system) {
    return system != 0 && g_fine_system.load(std::memory_order_acquire) == system;
}

void PS4_SYSV_ABI OnRasterize(VAddr jobs, s32 index) {
    const RasterJob job = Load<RasterJob>(jobs + static_cast<u64>(index) * sizeof(RasterJob));
    const u64 buffer = (job.buffer - job.system) / RasterBytes;
    if (!Fine(job.system) || buffer >= RasterCount) {
        Core::Recompiled::Call(g_rasterize, jobs, index);
        return;
    }
    RasterJob fine = job;
    fine.width = g_fine.width * 2;
    fine.height = g_fine.height * 2;
    const size_t size = static_cast<size_t>(fine.width) * fine.height;
    float* raster = g_fine.rasters.data() + buffer * size;
    std::fill_n(raster, size, 1.0f);
    fine.buffer = reinterpret_cast<VAddr>(raster);
    Core::Recompiled::Call(g_rasterize, reinterpret_cast<VAddr>(&fine), 0);
}

void PS4_SYSV_ABI OnMerge(VAddr jobs, s32 index) {
    if (!Fine(Load<VAddr>(jobs))) {
        Core::Recompiled::Call(g_merge, jobs, index);
        return;
    }
    const size_t width = static_cast<size_t>(g_fine.width) * 2;
    const s32 height = g_fine.height * 2;
    const size_t size = width * height;
    const s32 rows = (height + ReduceJobs - 1) / ReduceJobs;
    const s32 first = std::min(index * rows, height);
    const s32 last = std::min(first + rows, height);
    float* rasters = g_fine.rasters.data();
    for (size_t i = first * width; i < last * width; i++) {
        float depth = rasters[i];
        for (u32 buffer = 1; buffer < RasterCount; buffer++) {
            depth = std::min(depth, rasters[buffer * size + i]);
        }
        rasters[i] = depth;
    }
}

void PS4_SYSV_ABI OnReduce(VAddr jobs, s32 index) {
    const ReduceJob job = Load<ReduceJob>(jobs + static_cast<u64>(index) * sizeof(ReduceJob));
    if (!Fine(job.system)) {
        Core::Recompiled::Call(g_reduce, jobs, index);
        return;
    }
    const float offset = Load<float>(job.system + SystemDepthOffset);
    const float scale = Load<float>(job.system + SystemDepthScale);
    const auto depth = [offset, scale](float nearest) {
        return -offset + scale / (2.0f - -scale / (nearest + offset));
    };
    const s32 width = g_fine.width * 2;
    const s32 height = g_fine.height * 2;
    const float* raster = g_fine.rasters.data();
    // The farthest of each cell's rasters, as the game's reduce.
    const s32 rows = (g_fine.height + ReduceJobs - 1) / ReduceJobs;
    const s32 last = std::min((index + 1) * rows, g_fine.height);
    for (s32 y = std::min(index * rows, last); y < last; y++) {
        const float* top = raster + static_cast<size_t>(2 * y) * width;
        const float* bottom = top + width;
        for (s32 x = 0; x < g_fine.width; x++) {
            const float farthest = std::max(std::max(top[2 * x], top[2 * x + 1]),
                                            std::max(bottom[2 * x], bottom[2 * x + 1]));
            g_fine.cells[static_cast<size_t>(y) * g_fine.width + x] = depth(farthest);
        }
    }
    // The game's own grid holds the farthest of the rasters inside each of its cells, for its other
    // tests of it.
    auto* grid = reinterpret_cast<float*>(job.system + SystemGrid);
    for (s32 y = job.first; y < job.first + job.rows && y < GridHeight; y++) {
        const s32 top = (y * height + GridHeight - 1) / GridHeight;
        const s32 bottom = ((y + 1) * height + GridHeight - 1) / GridHeight;
        for (s32 x = 0; x < GridWidth; x++) {
            const s32 left = (x * width + GridWidth - 1) / GridWidth;
            const s32 right = ((x + 1) * width + GridWidth - 1) / GridWidth;
            float farthest = -std::numeric_limits<float>::infinity();
            for (s32 row = top; row < bottom; row++) {
                const float* cells = raster + static_cast<size_t>(row) * width;
                farthest = std::max(farthest, *std::max_element(cells + left, cells + right));
            }
            grid[y * GridWidth + x] = depth(farthest);
        }
    }
}

void PS4_SYSV_ABI TestNode(VAddr system, VAddr node);

// FUN_013f80d0 against the fine grid: a node is hidden when each face of its box is clipped away
// or behind the occluders at every cell; a parent's children are tested unless its box is all in
// front or all behind.
void TestFine(VAddr system, VAddr node) {
    u8* hidden = reinterpret_cast<u8*>(node + NodeHidden + Load<s32>(system + SystemView));
    if (Load<u8>(node + NodeUntested) != 0 || *hidden != 0 || Load<u8>(node + NodeExcluded) != 0 ||
        !(Load<float>(node + NodeWeight) > 0.0f) || Load<s32>(system + SystemIndices) == 0) {
        return;
    }
    const auto* centre = reinterpret_cast<const float*>(node + NodeCentre);
    const auto* half = reinterpret_cast<const float*>(node + NodeHalf);
    const auto* eye = reinterpret_cast<const float*>(system + SystemEye);
    const s32 children = Load<s32>(node + NodeChildren);
    const bool inside = std::abs(eye[0] - centre[0]) <= half[0] &&
                        std::abs(eye[1] - centre[1]) <= half[1] &&
                        std::abs(eye[2] - centre[2]) <= half[2];
    u8 behind = 3;
    if (!inside) {
        const auto* m = reinterpret_cast<const float*>(system + SystemClip);
        alignas(16) std::array<std::array<float, 4>, 8> clip;
        std::array<u8, 8> outcodes;
        for (u32 corner = 0; corner < 8; corner++) {
            const float x = centre[0] + ((corner & 1) != 0 ? half[0] : -half[0]);
            const float y = centre[1] + ((corner & 4) != 0 ? -half[1] : half[1]);
            const float z = centre[2] + ((corner & 2) != 0 ? half[2] : -half[2]);
            auto& c = clip[corner];
            for (u32 i = 0; i < 4; i++) {
                c[i] = m[12 + i] + x * m[i] + y * m[4 + i] + z * m[8 + i];
            }
            outcodes[corner] = static_cast<u8>(
                (c[3] < c[0] ? 0x01 : 0) | (c[0] < -c[3] ? 0x02 : 0) | (c[3] < c[1] ? 0x04 : 0) |
                (c[1] < -c[3] ? 0x08 : 0) | (c[3] < c[2] ? 0x10 : 0) | (c[2] < -c[3] ? 0x20 : 0));
        }
        Polygon polygon{};
        polygon.width = g_fine.width;
        polygon.height = g_fine.height;
        const float half_width = 0.5f * static_cast<float>(g_fine.width);
        const float half_height = 0.5f * static_cast<float>(g_fine.height);
        polygon.scale[0] = half_width;
        polygon.scale[1] = -half_height;
        polygon.scale[2] = 1.0f;
        polygon.scale[3] = 1.0f;
        polygon.offset[0] = half_width;
        polygon.offset[1] = half_height;
        float* cells = g_fine.cells.data();
        for (const auto& face : g_box_faces) {
            alignas(16) std::array<std::array<float, 4>, 4> vertices;
            std::array<u8, 4> codes;
            for (u32 i = 0; i < 4; i++) {
                vertices[i] = clip[face[i]];
                codes[i] = outcodes[face[i]];
            }
            const s32 clipped =
                Core::Recompiled::Call(g_clip, &polygon, 4, vertices[0].data(), codes.data(), 1);
            if (clipped == 3) {
                behind = 0;
                break;
            }
            if (clipped != 0) {
                continue;
            }
            behind &= Core::Recompiled::Call(g_raster, &polygon, cells, children == 0 ? 1 : 2);
            if (children == 0 ? behind != 2 : behind == 0) {
                behind = 0;
                break;
            }
        }
        if (children == 0) {
            if (behind != 0 && *hidden == 0) {
                *hidden = Hidden;
            }
            return;
        }
        if (behind != 0) {
            if (behind == 2 && *hidden == 0) {
                *hidden = Hidden;
            }
            return;
        }
    } else if (children == 0) {
        return;
    }
    VAddr child = Load<VAddr>(node + NodeChildList) + Load<u64>(node + NodeChildOffset);
    for (s32 i = 0; i < children; i++, child += ChildBytes) {
        TestNode(system, Load<VAddr>(child));
    }
}

void PS4_SYSV_ABI TestNode(VAddr system, VAddr node) {
    if (Fine(system)) {
        TestFine(system, node);
    } else {
        Core::Recompiled::Call(g_test, system, node);
    }
}

template <typename F>
bool Hook(VAddr module_base, const Hooks::Entry& entry, Xbyak::CodeGenerator& c, size_t capacity,
          const void* target, F& original) {
    const void* trampoline = nullptr;
    if (!Hooks::Hooked(Hooks::Replace(module_base, entry, c, capacity, target, &trampoline))) {
        return false;
    }
    original = reinterpret_cast<F>(const_cast<void*>(trampoline));
    return true;
}

} // namespace

bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    const auto game = [module_base](VAddr address) {
        return module_base + address - Hooks::CodeBase;
    };
    if (!Hook(module_base, Test, c, capacity, reinterpret_cast<const void*>(&TestNode), g_test)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the game's occlusion test is not the expected code");
        return false;
    }
    const u32 far_detail = Settings::Get().graphics.far_environment_detail;
    g_far_scale = far_detail > 200 ? 2.0f : far_detail > 100 ? 1.5f : 1.0f;
    g_clip = reinterpret_cast<ClipFunction>(game(Clip));
    g_raster = reinterpret_cast<RasterFunction>(game(Raster));
    std::memcpy(g_box_faces.data(), reinterpret_cast<const void*>(game(BoxFaces)),
                sizeof(g_box_faces));
    if (!Hooks::Holds(module_base, Build) || !Hooks::Holds(module_base, Rasterize) ||
        !Hooks::Holds(module_base, Merge) || !Hooks::Holds(module_base, Reduce) ||
        !Hooks::Hooked(Hooks::ObserveEntry(module_base, Build, c, capacity, &OnBuild, 0)) ||
        !Hook(module_base, Rasterize, c, capacity, reinterpret_cast<const void*>(&OnRasterize),
              g_rasterize) ||
        !Hook(module_base, Merge, c, capacity, reinterpret_cast<const void*>(&OnMerge), g_merge) ||
        !Hook(module_base, Reduce, c, capacity, reinterpret_cast<const void*>(&OnReduce),
              g_reduce)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the game's occlusion grid is not the expected code");
        return false;
    }
    return true;
}

} // namespace Gr2Port::OcclusionTest
