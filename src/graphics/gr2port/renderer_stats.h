// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <chrono>

#include "common/types.h"
#include "graphics/gr2port/memory.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/scene_ring.h"

// The render thread's counts and times, which it logs every ReportFrames frames.
namespace Gr2Port::Renderer {

inline constexpr u32 ReportFrames = 600;

/// GPU intervals per frame: the whole frame, the deformers, each cascade, the fog's cells, the
/// surfaces, the lines, the occlusion, the light, the forward draws, the fog's apply, the meter,
/// the bloom and the picture.
inline constexpr u32 Intervals = 12 + Scene::Cascades;

struct Stats {
    u64 game_frames = 0;
    u64 skipped = 0;
    u32 frames = 0;
    u32 timed = 0;
    // Render thread time spent recording and submitting, and spent waiting for a frame slot
    // and a swapchain image.
    double work_ms = 0.0;
    double wait_ms = 0.0;
    std::array<double, Intervals> gpu_ms{};
    // The shortest of each interval: a longer one may count another process's time slice.
    std::array<double, Intervals> gpu_min_ms = [] {
        std::array<double, Intervals> shortest;
        shortest.fill(1e9);
        return shortest;
    }();
    std::array<u64, Scene::Cascades> caster_indices{};
    u64 draws = 0;
    u64 dropped = 0;
    u64 capture_ns = 0;
    std::array<u64, static_cast<u32>(Scene::CapturePart::Count)> capture_parts_ns{};
    // Each frame's capture, for their median: work on other threads makes some much longer.
    std::array<u32, ReportFrames> captures{};
    // Each drawn frame's gap to the game's frame before it and to the last present, in us.
    std::array<u32, ReportFrames> game_gaps{};
    std::array<u32, ReportFrames> present_gaps{};
    u64 untextured = 0;
    u64 skinned = 0;
    u64 deformed = 0;
    u64 deformed_waiting = 0;
    u64 skin_jobs = 0;
    u64 dropped_skins = 0;
    u64 soft_body_jobs = 0;
    std::array<u64, static_cast<u32>(Scene::SoftBodyDrop::Count)> dropped_soft_bodies{};
    u64 spheres = 0;
    u64 decals = 0;
    u64 dropped_decals = 0;
    u64 materials = 0;
    u64 dropped_materials = 0;
    u64 contours = 0;
    u64 dropped_contours = 0;
    u64 contour_triangles = 0;
    u64 leaves = 0;
    u64 leaf_shadows = 0;
    u64 dropped_leaves = 0;
    u64 grass = 0;
    u64 dropped_grass = 0;
    u64 branch_jobs = 0;
    u64 dropped_branch_jobs = 0;
    u64 branches = 0;
    u64 dropped_branches = 0;
    u64 world_decals = 0;
    u64 dropped_world_decals = 0;
    u64 glass_materials = 0;
    u64 dropped_glass = 0;
    u64 metaballs = 0;
    u64 dropped_metaballs = 0;
    u64 enemies = 0;
    u64 dropped_enemies = 0;
    // The world draws that moved on their own (Scene::DrawList::Moving).
    u64 moving = 0;
    u64 character_glass = 0;
    u64 dropped_character_glass = 0;
    u64 point_lights = 0;
    // Frames whose point lights ShadowTrace shadowed.
    u64 traced = 0;
    u64 particle_draws = 0;
    u64 particle_runs = 0;
    u64 particle_unported = 0;
    u64 particle_dropped = 0;
    u64 particle_refused = 0;
    u64 particle_live_effects = 0;
    u64 particle_capture_ns = 0;
    u64 palette_rows = 0;
    std::array<u64, Scene::ItemCategories> category_items{};
    u64 casters = 0;
    u64 skinned_casters = 0;
    u64 dropped_casters = 0;
    u64 deformed_casters = 0;
    u64 caster_draws = 0;
    u64 alpha_casters = 0;
    u64 indices = 0;
    u64 view_culled_indices = 0;
    u32 max_indices = 0;
    u32 refused = 0;
    u32 held_back = 0;
    // The most a frame wanted, and what found no room.
    u32 most_characters = 0;
    u32 most_palette_rows = 0;
    u32 most_clip_vertices = 0;
    u64 dropped_characters = 0;
    u64 past_clip_vertices = 0;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
};

/// Adds a recorded frame's counts.
void AddStats(Stats& stats, const Scene::Header& header, const SceneRing::Packet& packet);

/// Logs the counts and times of the last seconds. game_frames and skipped are the totals of the
/// game's frames and of those the renderer skipped. Reorders stats.captures.
void LogStats(Stats& stats, double seconds, u64 game_frames, u64 skipped, const Memory& memory);

/// Logs the gaps between the game's frames and between the presents, which it sorts.
void LogPacing(Stats& stats);

} // namespace Gr2Port::Renderer
