// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <span>
#include <string>

#include <fmt/format.h>

#include "common/logging/log.h"
#include "graphics/gr2port/deformers.h"
#include "graphics/gr2port/meshes.h"
#include "graphics/gr2port/renderer_stats.h"
#include "graphics/gr2port/textures.h"

namespace Gr2Port::Renderer {

namespace {

constexpr u32 DeformerInterval = 1;
constexpr u32 FirstCascadeInterval = 2;
constexpr u32 FogInterval = FirstCascadeInterval + Scene::Cascades;
constexpr u32 SurfacesInterval = FogInterval + 1;
constexpr u32 LinesInterval = SurfacesInterval + 1;
constexpr u32 OcclusionInterval = SurfacesInterval + 2;
constexpr u32 LightInterval = SurfacesInterval + 3;
constexpr u32 ForwardInterval = SurfacesInterval + 4;
constexpr u32 FogApplyInterval = SurfacesInterval + 5;
constexpr u32 MeterInterval = SurfacesInterval + 6;
constexpr u32 BloomInterval = SurfacesInterval + 7;
constexpr u32 PictureInterval = SurfacesInterval + 8;

} // namespace

void AddStats(Stats& stats, const Scene::Header& header, const SceneRing::Packet& packet) {
    stats.draws += header.draws;
    stats.materials += header.materials;
    stats.dropped_materials += header.dropped_materials;
    stats.contours += header.contours;
    stats.dropped_contours += header.dropped_contours;
    stats.contour_triangles += header.contour_triangles;
    stats.leaves += header.leaf_commands;
    for (const u32 commands : header.leaf_shadow_commands) {
        stats.leaf_shadows += commands;
    }
    stats.dropped_leaves += header.dropped_leaves;
    stats.grass += header.grass;
    stats.dropped_grass += header.dropped_grass;
    stats.branch_jobs += header.branch_jobs;
    stats.dropped_branch_jobs += header.dropped_branch_jobs;
    stats.branches += header.branches;
    stats.dropped_branches += header.dropped_branches;
    stats.world_decals += header.world_decals;
    stats.dropped_world_decals += header.dropped_world_decals;
    stats.glass_materials += header.glass_materials;
    stats.dropped_glass += header.dropped_glass;
    stats.metaballs += header.metaballs;
    stats.dropped_metaballs += header.dropped_metaballs;
    stats.enemies += header.enemies;
    stats.dropped_enemies += header.dropped_enemies;
    stats.moving += header.draw_commands[static_cast<u32>(Scene::DrawList::Moving)];
    stats.character_glass += header.character_glass;
    stats.dropped_character_glass += header.dropped_character_glass;
    stats.point_lights += header.point_lights;
    stats.traced +=
        reinterpret_cast<const Scene::Light*>(packet.data + Scene::LightOffset)->shadow_trace != 0;
    stats.particle_draws += header.particles.draws;
    stats.particle_runs += header.particles.runs;
    stats.particle_unported += header.particles.unported;
    stats.particle_dropped += header.particles.dropped;
    stats.particle_refused += header.particles.refused;
    stats.particle_live_effects += header.particles.live_effects;
    stats.particle_capture_ns += header.particles.capture_ns;
    stats.dropped += header.dropped;
    stats.capture_ns += header.capture_ns;
    for (u32 part = 0; part < stats.capture_parts_ns.size(); part++) {
        stats.capture_parts_ns[part] += header.capture_parts_ns[part];
    }
    stats.captures[stats.frames] = header.capture_ns;
    stats.game_gaps[stats.frames] = header.frame_gap_ns / 1000;
    stats.untextured += header.untextured;
    stats.skinned += header.skinned;
    stats.deformed += header.deformed;
    stats.deformed_waiting += header.deformed_waiting;
    stats.skin_jobs += header.skin_jobs;
    stats.dropped_skins += header.dropped_skins;
    stats.soft_body_jobs += header.soft_body_jobs;
    for (u32 reason = 0; reason < stats.dropped_soft_bodies.size(); reason++) {
        stats.dropped_soft_bodies[reason] += header.dropped_soft_bodies[reason];
    }
    stats.spheres += header.spheres;
    stats.decals += header.decals;
    stats.dropped_decals += header.dropped_decals;
    stats.palette_rows += header.palette_rows;
    stats.most_characters = std::max(stats.most_characters, header.characters);
    stats.most_palette_rows = std::max(stats.most_palette_rows, header.palette_rows);
    stats.most_clip_vertices =
        std::max(stats.most_clip_vertices, header.clip_vertices + header.past_clip_vertices);
    stats.dropped_characters += header.dropped_characters;
    stats.past_clip_vertices += header.past_clip_vertices;
    for (u32 c = 0; c < Scene::ItemCategories; c++) {
        stats.category_items[c] += header.category_items[c];
    }
    stats.indices += header.indices;
    stats.view_culled_indices += header.view_culled_indices;
    stats.max_indices = std::max(stats.max_indices, header.max_indices);
    stats.casters += header.casters;
    stats.skinned_casters += header.skinned_casters;
    stats.dropped_casters += header.dropped_casters;
    stats.deformed_casters += header.deformed_casters;
    for (u32 c = 0; c < Scene::Cascades; c++) {
        for (const u32 commands : header.caster_commands[c]) {
            stats.caster_draws += commands;
        }
        stats.alpha_casters += header.caster_commands[c][2] + header.caster_commands[c][3];
        stats.caster_indices[c] += header.caster_indices[c];
    }
}

void LogStats(Stats& stats, double seconds, u64 game_frames, u64 skipped, const Memory& memory) {
    const double game_fps = static_cast<double>(game_frames - stats.game_frames) / seconds;
    const double frames = std::max(stats.frames, 1u);
    const auto per_frame = [&](u64 total) { return static_cast<double>(total) / frames; };
    const auto megabytes = [](u64 bytes) { return static_cast<double>(bytes) / (1 << 20); };
    const double timed = std::max(stats.timed, 1u);
    const double gpu_ms = stats.gpu_ms[0] / timed;
    const std::span captures = std::span{stats.captures}.first(stats.frames);
    std::ranges::nth_element(captures, captures.begin() + captures.size() / 2);
    const auto capture_part = [&](Scene::CapturePart part) {
        return static_cast<double>(stats.capture_parts_ns[static_cast<u32>(part)]) * 1e-6 / frames;
    };
    const Meshes::Stats meshes = Meshes::TakeStats();
    const Textures::Stats textures = Textures::TakeStats();
    const Deformers::Stats deformers = Deformers::TakeStats();
    const Memory::Budget budget = memory.DeviceBudget();
    LOG_INFO(Render_Vulkan,
             "GR2port renderer: {:.1f} game frames/s, {} drawn in {:.1f} s, {} game frames "
             "skipped, per frame {:.3f} ms of render thread work, {:.3f} ms waiting for a "
             "frame slot and a swapchain image, {:.3f} ms on the GPU (deformers {:.3f}, cascades "
             "{:.3f} {:.3f} {:.3f}, fog {:.3f}, surfaces {:.3f}, lines {:.3f}, occlusion {:.3f}, "
             "light {:.3f}, forward {:.3f}, fog apply {:.3f}, meter {:.3f}, bloom {:.3f}, picture "
             "{:.3f}; shortest {:.3f}, deformers {:.3f}, cascades {:.3f} {:.3f} {:.3f}, fog "
             "{:.3f}, surfaces {:.3f}, lines {:.3f}, occlusion {:.3f}, light {:.3f}, forward "
             "{:.3f}, fog apply {:.3f}, meter {:.3f}, bloom {:.3f}, picture {:.3f})",
             game_fps, stats.frames, seconds, skipped - stats.skipped, stats.work_ms / frames,
             stats.wait_ms / frames, gpu_ms, stats.gpu_ms[DeformerInterval] / timed,
             stats.gpu_ms[FirstCascadeInterval] / timed,
             stats.gpu_ms[FirstCascadeInterval + 1] / timed,
             stats.gpu_ms[FirstCascadeInterval + 2] / timed, stats.gpu_ms[FogInterval] / timed,
             stats.gpu_ms[SurfacesInterval] / timed, stats.gpu_ms[LinesInterval] / timed,
             stats.gpu_ms[OcclusionInterval] / timed, stats.gpu_ms[LightInterval] / timed,
             stats.gpu_ms[ForwardInterval] / timed, stats.gpu_ms[FogApplyInterval] / timed,
             stats.gpu_ms[MeterInterval] / timed, stats.gpu_ms[BloomInterval] / timed,
             stats.gpu_ms[PictureInterval] / timed, stats.gpu_min_ms[0],
             stats.gpu_min_ms[DeformerInterval], stats.gpu_min_ms[FirstCascadeInterval],
             stats.gpu_min_ms[FirstCascadeInterval + 1], stats.gpu_min_ms[FirstCascadeInterval + 2],
             stats.gpu_min_ms[FogInterval], stats.gpu_min_ms[SurfacesInterval],
             stats.gpu_min_ms[LinesInterval], stats.gpu_min_ms[OcclusionInterval],
             stats.gpu_min_ms[LightInterval], stats.gpu_min_ms[ForwardInterval],
             stats.gpu_min_ms[FogApplyInterval], stats.gpu_min_ms[MeterInterval],
             stats.gpu_min_ms[BloomInterval], stats.gpu_min_ms[PictureInterval]);
    LOG_INFO(
        Render_Vulkan,
        "GR2port scene: per frame {:.0f} draws ({:.0f} skinned, {:.0f} deformed, {:.1f} with "
        "decals, {:.1f} without room for theirs, {:.0f} with materials, {:.1f} without room "
        "for theirs, {:.1f} outlines, {:.1f} not drawn, {:.0f} outline triangles, {:.1f} KB of "
        "palettes), {:.0f} items "
        "not "
        "drawn and {:.0f} deformed ones waiting for their "
        "copy, {:.0f} indices (largest draw {}, {:.0f} outside the view left out), {:.3f} ms of "
        "capture on the game's draw "
        "thread (median {:.3f}, shortest {:.3f}; constants {:.3f}, deformers {:.3f}, casters "
        "{:.3f}, world {:.3f}, characters {:.3f}), {} frames not drawn for too many indices, {} "
        "held back for room; {} "
        "meshes ({} skinned) in {:.1f} "
        "MB, {} waiting, {:.1f} MB uploaded, {} not drawable ({} with indices past their "
        "vertices), {} missed unloads, {} lost handles, {:.1f} of {} million indices held",
        per_frame(stats.draws), per_frame(stats.skinned), per_frame(stats.deformed),
        per_frame(stats.decals), per_frame(stats.dropped_decals), per_frame(stats.materials),
        per_frame(stats.dropped_materials), per_frame(stats.contours),
        per_frame(stats.dropped_contours), per_frame(stats.contour_triangles),
        static_cast<double>(stats.palette_rows) * 16 / 1024 / frames, per_frame(stats.dropped),
        per_frame(stats.deformed_waiting), per_frame(stats.indices), stats.max_indices,
        per_frame(stats.view_culled_indices), static_cast<double>(stats.capture_ns) * 1e-6 / frames,
        static_cast<double>(captures[captures.size() / 2]) * 1e-6,
        static_cast<double>(*std::ranges::min_element(captures)) * 1e-6,
        capture_part(Scene::CapturePart::Constants), capture_part(Scene::CapturePart::Deformers),
        capture_part(Scene::CapturePart::Casters), capture_part(Scene::CapturePart::World),
        capture_part(Scene::CapturePart::Characters), stats.refused, stats.held_back, meshes.meshes,
        meshes.skinned, megabytes(meshes.resident_bytes), meshes.pending,
        megabytes(meshes.uploaded_bytes), meshes.skipped, meshes.bad_indices, meshes.missed_unloads,
        meshes.lost_handles, static_cast<double>(meshes.indices_held) / (1 << 20),
        meshes.index_capacity >> 20);
    LOG_INFO(Render_Vulkan,
             "GR2port far shadow copies: {:.1f}M of the copied meshes' {:.1f}M indices kept",
             static_cast<double>(meshes.shadow_indices) / 1e6,
             static_cast<double>(meshes.shadow_source_indices) / 1e6);
    LOG_INFO(Render_Vulkan,
             "GR2port character room: most in a frame {} character draws and {:.1f} KB of "
             "palettes, {} character draws not drawn; most clip history vertices in a frame {}, "
             "{} without room",
             stats.most_characters, static_cast<double>(stats.most_palette_rows) * 16 / 1024,
             stats.dropped_characters, stats.most_clip_vertices, stats.past_clip_vertices);
    LOG_INFO(
        Render_Vulkan,
        "GR2port textures: per frame {:.0f} draws with a colour texture not converted; {} "
        "textures in {:.1f} MB, {} waiting, {:.1f} MB uploaded of {:.1f} MB of data; not "
        "converted: {} not a single 2D image or cube map, {} tiling or format, {} larger than "
        "their data, {} no memory; {} missed destroys; {} times no texture handle was free; {} "
        "meshes without texture coordinates, {} without normals",
        per_frame(stats.untextured), textures.textures, megabytes(textures.resident_bytes),
        textures.pending, megabytes(textures.uploaded_bytes),
        megabytes(textures.uploaded_data_bytes), textures.not_2d, textures.unsupported,
        textures.too_large, textures.failed, textures.missed_destroys, textures.no_handle,
        meshes.no_texcoord, meshes.no_normal);
    LOG_INFO(Render_Vulkan,
             "GR2port texture streaming: quality {}, budget {} MB, {:.1f} MB held, {} textures "
             "read in the last 2 s ({:.1f} MB at full size), {:.1f} MB for all at full size, {} "
             "with fewer levels; {} made smaller, {} larger ({:.1f} MB uploaded)",
             textures.quality, textures.limit_bytes >> 20, megabytes(textures.allocated_bytes),
             textures.used_textures, megabytes(textures.used_bytes), megabytes(textures.full_bytes),
             textures.reduced, textures.shrinks, textures.grows, megabytes(textures.grow_bytes));
    LOG_INFO(
        Render_Vulkan,
        "GR2port shadows: per frame {:.0f} casters ({:.0f} skinned, {:.0f} deformed) in {:.0f} "
        "cascade draws ({:.0f} alpha-tested) of {:.0f} {:.0f} {:.0f} indices; {:.0f} not "
        "drawn",
        per_frame(stats.casters), per_frame(stats.skinned_casters),
        per_frame(stats.deformed_casters), per_frame(stats.caster_draws),
        per_frame(stats.alpha_casters), per_frame(stats.caster_indices[0]),
        per_frame(stats.caster_indices[1]), per_frame(stats.caster_indices[2]),
        per_frame(stats.dropped_casters));
    LOG_INFO(Render_Vulkan,
             "GR2port vegetation: per frame {:.1f} leaf draws, {:.1f} leaf shadow draws, {:.1f} "
             "leaf items not drawn, {:.1f} grass instances, {:.1f} grass items not drawn, {:.1f} "
             "branch jobs, {:.1f} Branch records not run, {:.1f} ribbons, {:.1f} ribbon items not "
             "drawn",
             per_frame(stats.leaves), per_frame(stats.leaf_shadows),
             per_frame(stats.dropped_leaves), per_frame(stats.grass),
             per_frame(stats.dropped_grass), per_frame(stats.branch_jobs),
             per_frame(stats.dropped_branch_jobs), per_frame(stats.branches),
             per_frame(stats.dropped_branches));
    LOG_INFO(Render_Vulkan, "GR2port world decals: per frame {:.1f} drawn, {:.1f} not drawn",
             per_frame(stats.world_decals), per_frame(stats.dropped_world_decals));
    LOG_INFO(Render_Vulkan, "GR2port glass: per frame {:.1f} drawn, {:.1f} not drawn",
             per_frame(stats.glass_materials), per_frame(stats.dropped_glass));
    LOG_INFO(Render_Vulkan, "GR2port metaballs: per frame {:.1f} drawn, {:.1f} not drawn",
             per_frame(stats.metaballs), per_frame(stats.dropped_metaballs));
    LOG_INFO(Render_Vulkan, "GR2port enemies: per frame {:.1f} drawn, {:.1f} not drawn",
             per_frame(stats.enemies), per_frame(stats.dropped_enemies));
    LOG_INFO(Render_Vulkan, "GR2port moving world draws: per frame {:.1f}",
             per_frame(stats.moving));
    LOG_INFO(Render_Vulkan, "GR2port character glass: per frame {:.1f} drawn, {:.1f} not drawn",
             per_frame(stats.character_glass), per_frame(stats.dropped_character_glass));
    LOG_INFO(Render_Vulkan, "GR2port point lights: per frame {:.1f}, traced in {} of {} frames",
             per_frame(stats.point_lights), stats.traced, stats.frames);
    LOG_INFO(Render_Vulkan,
             "GR2port particles: per frame {:.1f} live effects, {:.1f} draws in {:.1f} runs, "
             "{:.1f} items not ported, {:.1f} dropped, {:.3f} ms capture, {} frames refused",
             per_frame(stats.particle_live_effects), per_frame(stats.particle_draws),
             per_frame(stats.particle_runs), per_frame(stats.particle_unported),
             per_frame(stats.particle_dropped),
             static_cast<double>(stats.particle_capture_ns) * 1e-6 / frames,
             stats.particle_refused);
    std::string categories;
    for (u32 c = 0; c < Scene::ItemCategories; c++) {
        if (stats.category_items[c] != 0) {
            categories += fmt::format(" {}:{:.0f}", c, per_frame(stats.category_items[c]));
        }
    }
    LOG_INFO(Render_Vulkan, "GR2port categories: items per frame{}", categories);
    const auto dropped_soft_bodies = [&](Scene::SoftBodyDrop reason) {
        return per_frame(stats.dropped_soft_bodies[static_cast<u32>(reason)]);
    };
    LOG_INFO(Render_Vulkan,
             "GR2port deformers: per frame {:.1f} skin jobs, {:.1f} Skin records not run, {:.1f} "
             "SoftBody jobs, SoftBody records not run: {:.1f} mesh not uploaded, {:.1f} copy not "
             "ready, {:.1f} record mismatch, {:.1f} constants, {:.1f} job cap; {:.1f} effector "
             "spheres; {} instance copies in {:.2f} of {:.1f} MB in {} blocks, {} without room, {} "
             "with a layout not their shape's, {} freed unused; {} meshes with cloth, {} with "
             "cloth data out of range",
             per_frame(stats.skin_jobs), per_frame(stats.dropped_skins),
             per_frame(stats.soft_body_jobs), dropped_soft_bodies(Scene::SoftBodyDrop::Mesh),
             dropped_soft_bodies(Scene::SoftBodyDrop::Copy),
             dropped_soft_bodies(Scene::SoftBodyDrop::Record),
             dropped_soft_bodies(Scene::SoftBodyDrop::Constants),
             dropped_soft_bodies(Scene::SoftBodyDrop::JobCap), per_frame(stats.spheres),
             deformers.instances, megabytes(deformers.resident_bytes),
             megabytes(deformers.block_bytes), deformers.blocks, deformers.pending,
             deformers.unsupported, deformers.retired, meshes.cloth, meshes.bad_cloth);
    LOG_INFO(Render_Vulkan,
             "GR2port memory: device-local {} MB of a {} MB budget used by the process, {} MB by "
             "the renderer, {} MB of it in buffers and images",
             budget.usage >> 20, budget.budget >> 20, budget.own >> 20, budget.allocated >> 20);
}

void LogPacing(Stats& stats) {
    const auto log_gaps = [&](const char* what, std::array<u32, ReportFrames>& gaps) {
        const std::span sorted = std::span{gaps}.first(stats.frames);
        std::ranges::sort(sorted);
        const auto over = [&](u32 ms) {
            return sorted.end() - std::ranges::upper_bound(sorted, ms * 1000);
        };
        LOG_INFO(Render_Vulkan,
                 "GR2port pacing: {} median {:.2f} ms, 99% {:.2f}, longest {:.2f}; {} over 20 ms, "
                 "{} over 33 ms, {} over 50 ms, {} over 90 ms",
                 what, sorted[sorted.size() / 2] / 1000.0,
                 sorted[sorted.size() * 99 / 100] / 1000.0, sorted.back() / 1000.0, over(20),
                 over(33), over(50), over(90));
    };
    log_gaps("game frames", stats.game_gaps);
    log_gaps("presents", stats.present_gaps);
}

} // namespace Gr2Port::Renderer
