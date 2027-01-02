// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include "common/logging/log.h"
#include "common/memory_patcher.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/capture.h"
#include "graphics/gr2port/capture_layout.h"
#include "graphics/gr2port/capture_math.h"
#include "graphics/gr2port/capture_writer.h"
#include "graphics/gr2port/catcher_note.h"
#include "graphics/gr2port/catcher_test.h"
#include "graphics/gr2port/deformers.h"
#include "graphics/gr2port/effect_emitter.h"
#include "graphics/gr2port/frame_stats.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/low_latency.h"
#include "graphics/gr2port/meshes.h"
#include "graphics/gr2port/particle_capture.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/scene_ring.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/shape_layout.h"
#include "graphics/gr2port/textures.h"
#include "graphics/gr2port/ui_capture.h"
#include "graphics/gr2port/vblank.h"
#include "graphics/gr2port/view_constants.h"

namespace Gr2Port::Capture {

namespace {

std::atomic<u64> g_frames{0};
// The length of the game's frames so far, in 30 fps frames.
double g_game_time = 0.0;
// Whether frames are captured.
std::atomic<bool> g_capturing{true};
// The game's frames since the last frame rate report, and the gaps between them.
constexpr auto FrameRatePeriod = std::chrono::seconds{2};
constexpr auto LongGap = std::chrono::milliseconds{50};
u32 g_rate_frames = 0;
u32 g_rate_long_gaps = 0;
std::chrono::steady_clock::time_point g_rate_start;
std::chrono::steady_clock::time_point g_rate_last;
std::chrono::steady_clock::duration g_rate_longest{};
// When the last frame's capture began.
std::chrono::steady_clock::time_point g_last_frame_start;
// Above 30 fps a frame waits for the renderer to take the last one and to free a slot, so none is
// skipped. The wait ends one 30 fps frame after the last publish: the game's step is never longer,
// so a longer wait would slow the game.
constexpr auto LongestFrame = std::chrono::nanoseconds{1'000'000'000 / 30};
// When the last frame went to the renderer.
std::chrono::steady_clock::time_point g_last_publish;

// Items are scattered through the pool and point at scattered objects. The loops prefetch the
// item Lookahead places ahead, and the objects of the item half as far ahead.
constexpr s32 Lookahead = 8;
constexpr u64 LineBytes = 64;

void Prefetch(VAddr address) {
    __builtin_prefetch(reinterpret_cast<const void*>(address));
}

// The gradation of a material, past its item's matrices.
constexpr u64 GradationBytes = 32;

// What a loop over items fetches ahead besides what every item has.
struct Ahead {
    // The offset of GradationBytes more of the item's first constants.
    u64 more = None;
    // The items have shapes, whose mesh records are fetched too, a quarter as far ahead: the
    // shape's handle is in the cache by then.
    bool shaped = false;
    // The item's texture objects: the offset of the first and how many follow one another. Their
    // records are fetched with the mesh's, once the objects have come.
    u64 textures = None;
    u32 texture_count = 0;
};

// Fetches an item's submesh, its shape's handle (just before the index buffer object), its
// matrices, what ahead names and, if it has them, its pixel constants.
void PrefetchObjects(VAddr item, u64 matrices, u64 pixel_constants, const Ahead& ahead) {
    const VAddr submesh = Load<VAddr>(item + ItemSubmesh);
    Prefetch(submesh);
    Prefetch(submesh + SubmeshRange);
    Prefetch(Load<VAddr>(item + ItemIndexBuffer) - 4);
    // Constants start anywhere in a line: the line of their last byte is fetched too.
    const VAddr constants = Load<VAddr>(item + matrices);
    Prefetch(constants);
    Prefetch(constants + MatrixBytes - 1);
    if (ahead.more != None) {
        Prefetch(constants + ahead.more);
        Prefetch(constants + ahead.more + GradationBytes - 1);
    }
    if (ahead.textures != None) {
        Textures::Prefetch(reinterpret_cast<const VAddr*>(item + ahead.textures),
                           ahead.texture_count);
    }
    if (pixel_constants == None) {
        return;
    }
    Prefetch(constants + 2 * MatrixBytes - 1);
    const VAddr pixels = Load<VAddr>(item + pixel_constants);
    Prefetch(pixels);
    Prefetch(pixels + LineBytes);
    Prefetch(pixels + 2 * LineBytes);
    Prefetch(pixels + MainPixelConstantBytes - 1);
}

// What Writer::Add reads of a category's item: the gradation of G2_BG_Main and of the layers, and
// the texture objects after the colour texture, which are G2_BG_Main's four maps, a character's
// three maps and decal, the layers' other seven maps, a gem's normal map and the rooms' three maps.
constexpr Ahead AheadOf(const Category& category) {
    return {
        .more = category.main_material || category.layers ? MainGradation : None,
        .shaped = true,
        .textures = category.texture,
        .texture_count = category.texture == None                       ? 0u
                         : category.main_material || category.character ? 5u
                         : category.layers                              ? 8u
                         : category.rooms                               ? 4u
                         : category.gem                                 ? 2u
                                                                        : 1u,
    };
}
static_assert(MainLayeredColor == MainCategory.texture + 8 &&
              MainNormalMap == MainLayeredColor + 8 && MainLayeredNormal == MainNormalMap + 8 &&
              MainMask == MainLayeredNormal + 8);
static_assert(CharacterNormalMap == CharacterCategory.texture + 8 &&
              CharacterReflection == CharacterNormalMap + 8 &&
              CharacterDetail == CharacterReflection + 8 &&
              CharacterCategory.decal == CharacterDetail + 8);
static_assert(LayerColorMaps == WorldCategories[0].texture && WorldCategories[0].layers &&
              LayerNormalMaps == LayerColorMaps + 4 * 8);
static_assert(GemColorMap == WorldCategories[2].texture && WorldCategories[2].gem &&
              GemNormalMap == GemColorMap + 8);
static_assert(WorldCategories[3].rooms && RoomsNormalMap == WorldCategories[3].texture + 8 &&
              RoomsCubeMap == RoomsNormalMap + 8 && RoomsPlaneMap == RoomsCubeMap + 8);

template <typename ItemAt, typename Visit>
void ForEachItem(s32 count, u64 matrices, u64 pixel_constants, ItemAt item_at, Visit visit,
                 const Ahead& ahead = {}) {
    for (s32 i = 0; i < count; i++) {
        if (i + Lookahead < count) {
            Prefetch(item_at(i + Lookahead));
            // An item with pixel constants holds its pointers in its second line.
            if (pixel_constants != None) {
                Prefetch(item_at(i + Lookahead) + LineBytes);
            }
        }
        if (i + Lookahead / 2 < count) {
            PrefetchObjects(item_at(i + Lookahead / 2), matrices, pixel_constants, ahead);
        }
        if (ahead.shaped && i + Lookahead / 4 < count) {
            const VAddr next = item_at(i + Lookahead / 4);
            const VAddr index_buffer = Load<VAddr>(next + ItemIndexBuffer);
            if (index_buffer != 0) {
                Meshes::Prefetch(index_buffer - ShapeIndexBuffer);
            }
            if (ahead.textures != None) {
                Textures::PrefetchRecords(reinterpret_cast<const VAddr*>(next + ahead.textures),
                                          ahead.texture_count);
            }
        }
        visit(item_at(i));
    }
}

// The effector constants and spheres as the game's effector program reads them.
void WriteEffectors(VAddr view, u8* packet, Writer& writer) {
    auto* effectors = reinterpret_cast<Scene::Effectors*>(packet + Scene::EffectorsOffset);
    const float start = Load<float>(view + ViewGridNear);
    const u32 count = Load<u32>(view + ViewSphereCount);
    const VAddr spheres = Load<VAddr>(view + ViewSpheres);
    const u32 copied = spheres != 0 ? std::min(count, Scene::MaxSpheres) : 0;
    LoadBytes(effectors->view, view + ViewMatrix, sizeof(effectors->view));
    effectors->depth = GridFar - start;
    effectors->start = start;
    effectors->slice = (GridFar - start) * 0.1f;
    effectors->count = copied;
    effectors->projection_x = Load<float>(view + ViewProjectionX);
    effectors->projection_y = Load<float>(view + ViewProjectionY);
    LoadBytes(effectors->spheres, spheres, copied * SphereBytes);
    writer.SetSpheres(count);
}

GridConstants ReadGridConstants(VAddr view) {
    const float start = Load<float>(view + ViewGridNear);
    GridConstants grid{
        .matrix = Load<std::array<float, 16>>(view + ViewGridMatrix),
        .spheres = Load<u32>(view + ViewSphereCount),
        .fade = {(GridFadeStart - start) * (1.0f / (GridFar - start)), (GridFar - start) * 0.125f},
    };
    const float depth_scale = 1.0f / (start + GridFar);
    for (u32 column = 0; column < 4; column++) {
        grid.matrix[column * 4 + 2] *= depth_scale;
    }
    return grid;
}

// The Branch kernel's literals as the loaded executable holds them, with its patches applied.
Scene::BranchTiming ReadBranchTiming() {
    const VAddr eboot = MemoryPatcher::g_eboot_address;
    return {
        .steady_phase = Load<float>(eboot + BranchSteadyPhase),
        .shaken_phase = Load<float>(eboot + BranchShakenPhase),
        .start_phase = Load<float>(eboot + BranchStartPhase),
        .shake_frames = Load<float>(eboot + BranchShakeFrames),
    };
}

double AdvanceGameTime() {
    const float share = Load<float>(MemoryPatcher::g_eboot_address + FrameShare - Hooks::CodeBase);
    // Without an fps patch each frame is one 30 fps frame.
    g_game_time += share > 0.0f ? share : 1.0f;
    return g_game_time;
}

// A written scene that waits for the particle manager's steps and the screen drawing.
struct PendingPacket {
    VAddr view = 0;
    VAddr world_target = 0;
    u8* packet = nullptr;
    u64 frame = 0;
    Scene::Header header{};
};
PendingPacket g_pending;
// The frame graph ran without a packet: the frame's screen drawing has none either.
bool g_skipped_frame = false;

u32 NanosecondsSince(std::chrono::steady_clock::time_point start) {
    return static_cast<u32>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now() - start)
                                .count());
}

// The nanoseconds from the last frame's capture to this one's, which began at start.
u32 FrameGap(std::chrono::steady_clock::time_point start) {
    const s64 gap =
        std::chrono::duration_cast<std::chrono::nanoseconds>(start - g_last_frame_start).count();
    g_last_frame_start = start;
    return static_cast<u32>(std::min<s64>(gap, std::numeric_limits<u32>::max()));
}

void PublishPending() {
    if (g_pending.packet != nullptr) {
        std::memcpy(g_pending.packet, &g_pending.header, sizeof(g_pending.header));
        // Above its own 30 fps the game waits for its renderer.
        static const u32 frame_rate = Settings::Get().game.frame_rate;
        const bool follow_renderer = Vblank::FrameRate(frame_rate) > 30;
        if (follow_renderer && SceneRing::WaitRenderer(g_last_publish + LongestFrame)) {
            // The renderer sets this frame's length: the step follows the frames' real lengths.
            std::atomic_ref<u32>{
                *reinterpret_cast<u32*>(MemoryPatcher::g_eboot_address + NearFrames)}
                .store(0, std::memory_order_relaxed);
        }
        // Frames that draw into targets later frames read are always drawn.
        SceneRing::Publish(g_pending.frame,
                           g_pending.world_target != 0 || g_pending.header.ui.fresh_targets != 0);
        g_last_publish = std::chrono::steady_clock::now();
        g_pending.packet = nullptr;
    }
}

void LogFrameRate(std::chrono::steady_clock::time_point now, bool capturing) {
    if (g_rate_frames == 0) {
        g_rate_start = now;
    } else {
        const auto gap = now - g_rate_last;
        g_rate_longest = std::max(g_rate_longest, gap);
        g_rate_long_gaps += gap > LongGap ? 1 : 0;
    }
    g_rate_last = now;
    g_rate_frames++;
    if (now - g_rate_start < FrameRatePeriod) {
        return;
    }
    const double seconds = std::chrono::duration<double>(now - g_rate_start).count();
    const double rate = (g_rate_frames - 1) / seconds;
    LOG_INFO(Render_Vulkan,
             "GR2port frame rate: {:.1f} game frames/s, longest gap {:.1f} ms, {} gaps over 50 ms; "
             "GR2port {}",
             rate, std::chrono::duration<double, std::milli>(g_rate_longest).count(),
             g_rate_long_gaps, capturing ? "on" : "off");
    EffectEmitter::Report();
    if (!capturing) {
        FrameStats::Publish({.game_fps = rate});
    }
    g_rate_frames = 0;
    g_rate_long_gaps = 0;
    g_rate_longest = {};
}

// Updates each movie screen once a frame in place of the game's draw loop, which does not run.
void UpdateScreens(VAddr view) {
    const VAddr items = Load<VAddr>(view + ViewItems);
    const VAddr keys = Load<VAddr>(view + ViewKeys);
    const s32 first = Load<s32>(view + ViewCategoryFirst + VisionCategory.index * 4);
    const s32 count = Load<s32>(view + ViewCategoryCount + VisionCategory.index * 4);
    const VAddr key = keys + static_cast<s64>(first - Load<s32>(view + ViewKeyCount)) * 4;
    for (s32 i = 0; i < count; i++) {
        const VAddr item = KeyItem(items, Load<u32>(key + i * 4));
        const VAddr source = Load<VAddr>(item + VisionSource);
        const VAddr player = source != 0 ? Load<VAddr>(source) : 0;
        if (Load<s32>(item + VisionUpdates) >= 0 || player == 0) {
            continue;
        }
        const auto update =
            reinterpret_cast<PlayerUpdateFunction>(Load<VAddr>(Load<VAddr>(player) + PlayerUpdate));
        Core::Recompiled::Call(update, player);
    }
}

} // namespace

void OnFrame(VAddr frame_graph, VAddr view) {
    PublishPending();
    const auto start = std::chrono::steady_clock::now();
    const u64 frame = g_frames.load(std::memory_order_relaxed) + 1;
    g_frames.store(frame, std::memory_order_relaxed);
    const double game_time = AdvanceGameTime();
    if (Catcher::On) {
        Catcher::Test::Game(frame);
    }
    const bool capturing = g_capturing.load(std::memory_order_relaxed);
    LogFrameRate(start, capturing);
    UpdateScreens(view);
    if (!capturing) {
        return;
    }
    u8* const packet = SceneRing::Begin(Load<VAddr>(view + ViewWorldTarget) != 0);
    if (packet == nullptr) {
        g_skipped_frame = true;
        return;
    }
    LowLatency::Draws(frame);
    StartFrame(frame);
    Writer writer{packet, SceneRing::Address(packet), SceneRing::WritingRoom(), frame, start};
    WriteShadows(view, packet, writer);
    WriteSky(frame_graph, view, packet, writer);
    WriteGrade(view, packet);
    WriteParticleColorScene(view, packet);
    const u32 point_lights = WriteLight(frame_graph, view, packet);
    WriteMotionBlur(frame_graph, view, packet);
    WriteCamera(view, packet);
    const FogHeader fog = WriteFog(frame_graph, view, packet);
    const VAddr hatching = Load<VAddr>(frame_graph + FrameGraphHatching);
    writer.SetHatching(Textures::Get(hatching));
    writer.SetProjection(Load<Matrix>(view + ViewProjection));
    writer.EndPart(Scene::CapturePart::Constants);
    const VAddr records = Load<VAddr>(view + ViewDeformers);
    const VAddr list = Load<VAddr>(view + ViewDeformerList);
    if (records != 0 && list != 0) {
        const auto record = [records, list](u32 e) {
            return records + (static_cast<u64>(Load<u32>(list + e * 4) & 0xffff) << 6);
        };
        const auto range = [view](u32 kind) {
            return std::pair<u32, u32>{Load<u16>(view + ViewDeformerRanges + kind * 2),
                                       Load<u16>(view + ViewDeformerRanges + (kind + 1) * 2)};
        };
        const auto [first_skin, end_skin] = range(KindSkin);
        for (u32 e = first_skin; e < end_skin; e++) {
            writer.AddSkin(record(e));
        }
        const auto [first_soft_body, end_soft_body] = range(KindSoftBody);
        const auto [first_branch, end_branch] = range(KindBranch);
        const auto [first_grass, end_grass] = range(KindGrass);
        if (first_soft_body < end_soft_body || first_branch < end_branch ||
            first_grass < end_grass) {
            WriteEffectors(view, packet, writer);
        }
        if (first_soft_body < end_soft_body) {
            const GridConstants grid = ReadGridConstants(view);
            for (u32 e = first_soft_body; e < end_soft_body; e++) {
                writer.AddSoftBody(record(e), grid);
            }
        }
        if (first_branch < end_branch) {
            writer.SetBranchTiming(ReadBranchTiming());
        }
        for (u32 e = first_branch; e < end_branch; e++) {
            writer.AddBranchJob(record(e));
        }
        for (u32 e = first_grass; e < end_grass; e++) {
            writer.AddGrassRecord(record(e));
        }
    }
    writer.EndPart(Scene::CapturePart::Deformers);
    const VAddr items = Load<VAddr>(view + ViewItems);
    const VAddr keys = Load<VAddr>(view + ViewKeys);
    const s32 key_count = Load<s32>(view + ViewKeyCount);
    const auto keyed = [items, keys, key_count, view](u32 category) {
        const s32 first = Load<s32>(view + ViewCategoryFirst + category * 4);
        const VAddr key = keys + static_cast<s64>(first - key_count) * 4;
        return [items, key](s32 i) { return KeyItem(items, Load<u32>(key + i * 4)); };
    };
    for (const CasterCategory& category : CasterCategories) {
        const s32 count = Load<s32>(view + ViewCategoryCount + category.index * 4);
        ForEachItem(count, CasterWorld, None, keyed(category.index),
                    [&](VAddr item) { writer.AddCaster(item, category); }, {.shaped = true});
    }
    ForEachItem(Load<s32>(view + ViewCategoryCount + LeafShadowCategory * 4), LeafDomainConstants,
                LeafPixelConstants, keyed(LeafShadowCategory),
                [&](VAddr item) { writer.AddLeafShadow(item); });
    writer.EndPart(Scene::CapturePart::Casters);
    const s32 list_bound = ListBound(view);
    const auto add_category = [&](const Category& category) {
        const s32 count =
            std::min(Load<s32>(view + ViewCategoryCount + category.index * 4), list_bound);
        ForEachItem(
            count, category.constants, category.material, keyed(category.index),
            [&](VAddr item) { writer.Add(item, category); }, AheadOf(category));
    };
    add_category(MainCategory);
    const VAddr batch = Load<VAddr>(view + ViewBatchList);
    if (batch != 0) {
        const VAddr entries = Load<VAddr>(batch);
        const s32 count = std::min(Load<s32>(batch + 8), BatchListBound);
        ForEachItem(
            count, MainCategory.constants, MainCategory.material,
            [items, entries](s32 i) {
                return items + static_cast<u32>(Load<u32>(entries + i * 8 + 4) << 6);
            },
            [&](VAddr item) { writer.Add(item, MainCategory); }, AheadOf(MainCategory));
    }
    for (const Category& category : WorldCategories) {
        add_category(category);
    }
    const s32 metaball_items =
        std::min(Load<s32>(view + ViewCategoryCount + MetaballCategory * 4), list_bound);
    if (metaball_items > 0) {
        const auto metaball_at = keyed(MetaballCategory);
        static std::vector<MetaballSphereOf> spheres;
        spheres.resize(metaball_items);
        for (s32 i = 0; i < metaball_items; i++) {
            const VAddr item = metaball_at(i);
            spheres[i] = {item, Load<std::array<float, 4>>(item + MetaballSphere)};
        }
        const std::span<const MetaballSphereOf> all{spheres.data(),
                                                    static_cast<size_t>(metaball_items)};
        ForEachItem(metaball_items, MetaballVertexConstants, MetaballPixelConstants, metaball_at,
                    [&](VAddr item) { writer.AddMetaball(item, all); });
    }
    ForEachItem(Load<s32>(view + ViewCategoryCount + EnemyCategory * 4), EnemyVertexConstants,
                EnemyPixelConstants, keyed(EnemyCategory),
                [&](VAddr item) { writer.AddEnemy(item, false, view, frame_graph); });
    ForEachItem(Load<s32>(view + ViewCategoryCount + EnemyCoreCategory * 4),
                EnemyCoreVertexConstants, EnemyCorePixelConstants, keyed(EnemyCoreCategory),
                [&](VAddr item) { writer.AddEnemy(item, true, view, frame_graph); });
    ForEachItem(Load<s32>(view + ViewCategoryCount + EnemySelfTranslucentCoreCategory * 4),
                EnemyCoreVertexConstants, EnemyCorePixelConstants,
                keyed(EnemySelfTranslucentCoreCategory), [&](VAddr item) {
                    writer.AddEnemy(item, true, view, frame_graph,
                                    Scene::EnemySelfTranslucentLists);
                });
    ForEachItem(Load<s32>(view + ViewCategoryCount + EnemyCoreAlphaCategory * 4),
                EnemyCoreVertexConstants, EnemyCorePixelConstants, keyed(EnemyCoreAlphaCategory),
                [&](VAddr item) {
                    writer.AddEnemy(item, true, view, frame_graph, Scene::EnemyAlphaLists);
                });
    add_category(GlassCategory);
    ForEachItem(Load<s32>(view + ViewCategoryCount + BranchCategory * 4), LeafDomainConstants,
                BranchPixelConstants, keyed(BranchCategory),
                [&](VAddr item) { writer.AddBranch(item); });
    ForEachItem(Load<s32>(view + ViewCategoryCount + LeafCategory * 4), LeafDomainConstants,
                LeafPixelConstants, keyed(LeafCategory), [&](VAddr item) { writer.AddLeaf(item); });
    const s32 grass_items = Load<s32>(view + ViewCategoryCount + GrassCategory * 4);
    if (grass_items > 0) {
        const GrassView grass_view{
            .view = Load<Matrix>(view + ViewMatrix),
            .view_projection = Load<Matrix>(view + ViewGridMatrix),
            .cluster_scale = 1.0f / (Load<float>(view + ViewGridNear) + GridFar),
            .time_step = Load<float>(view + ViewTimeStep),
        };
        ForEachItem(grass_items, GrassGeometryConstants, GrassPixelConstants, keyed(GrassCategory),
                    [&](VAddr item) { writer.AddGrass(item, grass_view); });
        writer.AdvanceGrassPhase();
    }
    const u32 world_decals = std::min(Load<u32>(view + ViewWorldDecalCount), Scene::MaxWorldDecals);
    const VAddr decal_records = Load<VAddr>(view + ViewWorldDecals);
    if (world_decals != 0 && decal_records != 0) {
        const DecalView decal_view{
            .view = Load<Matrix>(view + ViewMatrix),
            .inverse_view = Load<Matrix>(view + ViewInverse),
            .projection = Load<Matrix>(view + ViewProjection),
        };
        for (u32 i = 0; i < world_decals; i++) {
            writer.AddWorldDecal(decal_records + i * WorldDecalBytes, decal_view);
        }
    }
    writer.AddMovingDraws(view);
    writer.EndPart(Scene::CapturePart::World);
    add_category(LambertCategory);
    add_category(LambertSkinnedCategory);
    add_category(VisionCategory);
    add_category(VisionGlowCategory);
    add_category(CharacterCategory);
    writer.MatchCharacterClips();
    writer.TakeSwappedClips();
    add_category(CharacterGlowCategory);
    add_category(SelfTranslucentCategory);
    add_category(InteriorCategory);
    ForEachItem(Load<s32>(view + ViewCategoryCount + CharacterGlassCategory * 4),
                CharacterGlassVertexConstants, CharacterGlassPixelConstants,
                keyed(CharacterGlassCategory), [&](VAddr item) { writer.AddCharacterGlass(item); });
    ForEachItem(Load<s32>(view + ViewCategoryCount + ContourCategory * 4), ContourVertexConstants,
                None, keyed(ContourCategory), [&](VAddr item) { writer.AddContour(item); });
    writer.ShareBlends();
    writer.AddEffects(view);
    ForEachItem(std::min(Load<s32>(view + ViewCategoryCount + WaterCategory * 4), list_bound),
                WaterVertexConstants, WaterPixelConstants, keyed(WaterCategory),
                [&](VAddr item) { writer.AddWater(item, view); });
    writer.CopyCommands();
    writer.EndPart(Scene::CapturePart::Characters);
    Scene::Header header = writer.Header();
    header.past_room =
        SceneRing::Want(header.room, writer.Used(), writer.PastRoom()) + Deformers::TakeRefused();
    CountClipVertices(frame, header);
    header.frame = frame;
    header.game_time = game_time;
    header.whole_frames =
        Load<float>(MemoryPatcher::g_eboot_address + FrameShare - Hooks::CodeBase) <= 0.0f;
    header.frame_gap_ns = FrameGap(start);
    header.point_lights = point_lights;
    header.fog = fog.flags;
    header.scene_scale = FrameScale();
    for (u32 i = 0; i < 2; i++) {
        header.fog_maps[i] = fog.maps[i];
        header.fog_darkness[i] = fog.darkness[i];
        header.fog_noise[i] = fog.noise[i];
    }
    header.bloom = (Load<float>(view + ViewBloomStrength) != 0.0f ? Scene::BloomOn : 0) |
                   (Load<float>(view + ViewBloomFeedback) > 0.0f ? Scene::BloomFeedback : 0);
    for (u32 c = 0; c < Scene::ItemCategories; c++) {
        const s32 count = Load<s32>(view + ViewCategoryCount + c * 4);
        header.category_items[c] = static_cast<u16>(std::clamp(count, 0, 0xffff));
    }
    header.capture_ns = NanosecondsSince(start);
    g_pending.packet = packet;
    g_pending.view = view;
    g_pending.world_target = Load<VAddr>(view + ViewWorldTarget);
    g_pending.frame = frame;
    g_pending.header = header;
}

void OnParticleList(VAddr fx) {
    if (g_pending.packet != nullptr) {
        const auto start = std::chrono::steady_clock::now();
        ParticleCapture::Write(fx, g_pending.view, g_pending.packet, g_pending.header);
        g_pending.header.particles.capture_ns = NanosecondsSince(start);
    }
}

void OnFrameEnd() {
    const bool skipped = g_skipped_frame;
    g_skipped_frame = false;
    if (skipped || (g_pending.packet == nullptr && !g_capturing.load(std::memory_order_relaxed))) {
        UiCapture::Skip();
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    if (g_pending.packet == nullptr) {
        // The screen drawing alone may write targets later frames read: it may take the last slot.
        u8* const packet = SceneRing::Begin(true);
        if (packet == nullptr) {
            UiCapture::Skip();
            return;
        }
        const u64 frame = g_frames.load(std::memory_order_relaxed) + 1;
        g_frames.store(frame, std::memory_order_relaxed);
        if (Catcher::On) {
            Catcher::Test::Game(frame);
        }
        g_pending = {.packet = packet, .frame = frame};
        LowLatency::Draws(frame);
        g_pending.header.frame = frame;
        g_pending.header.room = SceneRing::WritingRoom();
        g_pending.header.game_time = AdvanceGameTime();
        g_pending.header.ui.only = 1;
        g_pending.header.frame_gap_ns = FrameGap(start);
    }
    UiCapture::Write(g_pending.packet, SceneRing::Address(g_pending.packet), g_pending.header,
                     g_pending.world_target);
    g_pending.header.capture_ns += NanosecondsSince(start);
    PublishPending();
}

u64 Frames() {
    return g_frames.load(std::memory_order_relaxed);
}

void ToggleCapture() {
    g_capturing.store(!g_capturing.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

} // namespace Gr2Port::Capture
