// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include "graphics/gr2port/merged_draws.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

#include "graphics/gr2port/memory.h"
#include "graphics/gr2port/meshes.h"
#include "graphics/gr2port/pipeline.h"
#include "graphics/gr2port/scene_ring.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/shaders/drawn_indices_comp.h"
#include "graphics/gr2port/shaders/drawn_places_comp.h"
#include "graphics/gr2port/shaders/drawn_triangles_comp.h"
#include "graphics/gr2port/shaders/merged_draws_comp.h"
#include "graphics/gr2port/shadows.h"
#include "graphics/gr2port/upscaler.h"

namespace Gr2Port::MergedDraws {

namespace {

// A list the character, Lambert, world or shadow caster vertex programs draw: a draw list, or a
// cascade's caster list (the cascade times Scene::CasterLists plus the list); and the most indices
// of a draw it merges: a larger draw goes on its own.
struct List {
    Scene::DrawList list;
    u32 casters;
    u32 merged_limit;
};

// The character programs' draws wait out a long latency at any size. A world draw of more than
// 6144 indices takes far longer than its latency, and leaving the 50 or so of them out of the
// merged list leaves out about half of the world's indices; the casters are the world's draws.
constexpr u32 AnySize = ~0u;
constexpr u32 WorldLimit = 6144;
constexpr u32 NoCasters = ~0u;
constexpr std::array DrawLists{
    List{Scene::DrawList::OpaqueCulled, NoCasters, WorldLimit},
    List{Scene::DrawList::Opaque, NoCasters, WorldLimit},
    List{Scene::DrawList::AlphaCulled, NoCasters, WorldLimit},
    List{Scene::DrawList::Alpha, NoCasters, WorldLimit},
    List{Scene::DrawList::Character, NoCasters, AnySize},
    List{Scene::DrawList::Interior, NoCasters, AnySize},
    List{Scene::DrawList::Lambert, NoCasters, AnySize},
    List{Scene::DrawList::Vision, NoCasters, AnySize},
    List{Scene::DrawList::VisionGlow, NoCasters, AnySize},
    List{Scene::DrawList::CharacterGlow, NoCasters, AnySize},
    List{Scene::DrawList::Moving, NoCasters, WorldLimit},
};
// The first draw lists are the world's: those of World's opaque pass.
constexpr u32 WorldLists = 4;
constexpr u32 CasterListCount = Scene::Cascades * Scene::CasterLists;
// The draw lists, then the cascades' caster lists.
constexpr auto Lists = [] {
    std::array<List, DrawLists.size() + CasterListCount> lists{};
    std::ranges::copy(DrawLists, lists.begin());
    for (u32 i = 0; i < CasterListCount; i++) {
        lists[DrawLists.size() + i] = {Scene::DrawList::Count, i, WorldLimit};
    }
    return lists;
}();

// A list's commands, as the packet holds them: where they start, the list's first and their
// count.
const Scene::Command* CommandsOf(const SceneRing::Commands& commands, const List& list) {
    return list.casters == NoCasters ? commands.draws.data() : commands.casters.data();
}

u32 FirstOf(const Scene::Header& header, const List& list) {
    return list.casters == NoCasters
               ? Scene::FirstCommand(header, list.list)
               : Scene::FirstCasterCommand(header, list.casters / Scene::CasterLists,
                                           list.casters % Scene::CasterLists);
}

u32 CountOf(const Scene::Header& header, const List& list) {
    return list.casters == NoCasters ? header.draw_commands[static_cast<u32>(list.list)]
                                     : header.caster_commands[list.casters / Scene::CasterLists]
                                                             [list.casters % Scene::CasterLists];
}

// A draw as merged_draws.comp reads it: its indices in the meshes' index buffer, where they start
// in the merged list, and its record's place in its window of WindowRecords.
struct MergedDraw {
    u32 first_index;
    u32 index_count;
    u32 merged;
    u32 record;
};

struct Push {
    u64 mesh_indices;
    u64 draws;
    u64 merged;
};

// A merged index holds its draw's record in its upper 16 bits, less the first record of the
// draw's window of this many, which its run takes as its base instance.
constexpr u32 WindowRecords = 1u << 16;

// A run of a list's merged draws, from first in the merged list, whose records share the window
// from record; or a draw on its own, from first in the meshes' index buffer, with its record.
struct Segment {
    bool merged;
    u32 first;
    u32 count;
    u32 record;
};

// Up to PieceTriangles of a draw whose triangles are tested, as drawn_triangles.glsl's Piece.
struct Piece {
    u32 first_index;
    u32 triangles;
    u32 record;
    u32 window;
    u32 culled;
    u32 list_place;
    u32 rounded;
};
constexpr u32 PieceTriangles = 2048;

// Pieces in a row of a list whose records share a window, which become one draw: as
// drawn_places.comp's Run. A list seldom has more than one.
struct Run {
    u32 first;
    u32 end;
    u32 window;
};

struct TestPush {
    u64 mesh_indices;
    u64 pieces;
    u64 kept;
    u64 places;
    u64 draws;
    std::array<float, 2> view_scale;
    std::array<float, 2> view_middle;
    float greatest_scale;
};

struct PlacePush {
    u64 places;
    u64 runs;
    u64 draws;
    u32 pieces;
    u32 run_count;
    u32 first_index;
};

struct IndexPush {
    u64 mesh_indices;
    u64 pieces;
    u64 kept;
    u64 places;
    u64 merged;
    u32 merged_place;
};

// A frame slot's draws, which grow with its frames, and each list's segments in order; the pieces
// and runs of the lists whose triangles are tested, and each list's first run and the one past its
// last; and the buffers its frame replaced, freed when the slot comes round again, as its frame and
// the earlier ones are done then.
struct Slot {
    Buffer draws;
    Buffer pieces;
    Buffer runs;
    u32 piece_count = 0;
    u32 run_count = 0;
    u32 tested_triangles = 0;
    // The merged list's indices before those of the tested lists.
    u32 plain_indices = 0;
    std::array<std::array<u32, 2>, Lists.size()> list_runs{};
    std::vector<Buffer> retired;
    std::array<std::vector<Segment>, Lists.size()> segments;
};

const Device* g_device = nullptr;
Memory* g_memory = nullptr;
Pipeline g_pipeline;
std::vector<Slot> g_slots;
// The merged indices, which each frame writes anew once the earlier frames' draws have read them:
// at Max they take 128 MB.
Buffer g_indices;
// Whether the world's triangles are tested; the programs that do, and what they write: the
// triangles kept, the pieces' places and the runs' draws.
bool g_tests = false;
Pipeline g_test_pipeline;
Pipeline g_place_pipeline;
Pipeline g_index_pipeline;
Buffer g_kept;
Buffer g_places;
Buffer g_run_draws;
// The frame slot that merged each scene ring slot's packet last.
std::array<u32, SceneRing::Slots> g_frame_slots{};
// The frame slot Record merged last.
u32 g_recorded_slot = 0;

// Makes buffer anew, at least twice as large, when it holds less than bytes: the slot's last frame
// is done with it.
bool Hold(Buffer& buffer, u64 bytes, vk::BufferUsageFlags usage, Placement placement) {
    if (buffer.size >= bytes) {
        return true;
    }
    u64 size = std::max<u64>(2 * buffer.size, 64 << 10);
    while (size < bytes) {
        size *= 2;
    }
    g_memory->Destroy(buffer);
    buffer = g_memory->CreateBuffer(size, usage, placement);
    return static_cast<bool>(buffer.buffer);
}

// Whether the triangles of list l are tested: a list of the world's draws.
bool Tested(u32 l) {
    return g_tests && l < WorldLists;
}

// Makes one of the buffers that all frames share anew when it holds less than bytes: the frames
// before this one of slot can still read the old one.
bool HoldShared(Slot& slot, Buffer& buffer, u64 bytes, vk::BufferUsageFlags usage) {
    if (buffer.size < bytes && buffer.buffer) {
        slot.retired.push_back(std::exchange(buffer, {}));
    }
    return Hold(buffer, bytes, usage, Placement::Device);
}

// The indices of a command, which draws one instance, or none when blanked.
u32 IndicesOf(const Scene::Command& command) {
    return command.instance_count != 0 ? command.index_count : 0;
}

// Lists the pieces of the tested lists' draws for slot's frame, pieces in all, and their runs.
void ListPieces(Slot& slot, const Scene::Header& header, const SceneRing::Commands& commands,
                u32 pieces) {
    // The programs also write the place past the last piece, up to three after it.
    constexpr u32 PlaceRoom = 4;
    constexpr auto Storage = vk::BufferUsageFlagBits::eStorageBuffer;
    slot.list_runs = {};
    if (!Hold(slot.pieces, u64{pieces} * sizeof(Piece), Storage, Placement::Upload) ||
        !Hold(slot.runs, u64{pieces} * sizeof(Run), Storage, Placement::Upload) ||
        !HoldShared(slot, g_kept, u64{slot.tested_triangles} * sizeof(u32), Storage) ||
        !HoldShared(slot, g_places, u64{pieces + PlaceRoom} * sizeof(u32), Storage) ||
        !HoldShared(slot, g_run_draws, u64{pieces} * sizeof(vk::DrawIndexedIndirectCommand),
                    Storage | vk::BufferUsageFlagBits::eIndirectBuffer)) {
        return;
    }
    auto* const out = reinterpret_cast<Piece*>(slot.pieces.mapped);
    auto* const runs = reinterpret_cast<Run*>(slot.runs.mapped);
    u32 written = 0;
    u32 run_count = 0;
    u32 list_place = 0;
    for (u32 l = 0; l < Lists.size(); l++) {
        if (!Tested(l)) {
            continue;
        }
        const Scene::Command* const list =
            CommandsOf(commands, Lists[l]) + FirstOf(header, Lists[l]);
        const u32 first_run = run_count;
        Run run{};
        for (u32 i = 0; i < CountOf(header, Lists[l]); i++) {
            const u32 triangles = IndicesOf(list[i]) / 3;
            if (triangles == 0) {
                continue;
            }
            const u32 window = list[i].first_instance / WindowRecords * WindowRecords;
            if (run.end == run.first || run.window != window) {
                if (run.end != run.first) {
                    runs[run_count++] = run;
                }
                run = {.first = written, .end = written, .window = window};
            }
            for (u32 first = 0; first < triangles; first += PieceTriangles) {
                const u32 count = std::min(triangles - first, PieceTriangles);
                out[written++] = {
                    .first_index = list[i].first_index + 3 * first,
                    .triangles = count,
                    .record = list[i].first_instance - window,
                    .window = window,
                    // Even lists cull back faces.
                    .culled = l % 2 == 0 ? 1u : 0u,
                    .list_place = list_place,
                    .rounded = static_cast<u32>(list[i].vertex_offset),
                };
                list_place += count;
            }
            run.end = written;
        }
        if (run.end != run.first) {
            runs[run_count++] = run;
        }
        slot.list_runs[l] = {first_run, run_count};
    }
    slot.piece_count = written;
    slot.run_count = run_count;
}

} // namespace

bool TestsTriangles(const Device& d) {
    if (!Settings::Speedups() || d.driver_id != vk::DriverId::eMesaTurnip ||
        d.adreno_model / 100 != 6 || !d.storage_16bit) {
        return false;
    }
    // The test's workgroup is one subgroup.
    const auto chain =
        d.gpu.getProperties2<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceSubgroupProperties>(
            d.dispatch);
    const auto& subgroup = chain.get<vk::PhysicalDeviceSubgroupProperties>();
    return subgroup.subgroupSize >= 64 &&
           (subgroup.supportedStages & vk::ShaderStageFlagBits::eCompute) &&
           (subgroup.supportedOperations & vk::SubgroupFeatureFlagBits::eBallot);
}

bool Start(const Device& device, Memory& memory, u32 frames_in_flight) {
    g_device = &device;
    g_memory = &memory;
    g_slots.resize(frames_in_flight);
    g_pipeline = CreateComputePipeline(device, MERGED_DRAWS_COMP, sizeof(Push));
    g_tests = TestsTriangles(device);
    if (g_tests) {
        g_test_pipeline = CreateComputePipeline(device, DRAWN_TRIANGLES_COMP, sizeof(TestPush));
        g_place_pipeline = CreateComputePipeline(device, DRAWN_PLACES_COMP, sizeof(PlacePush));
        g_index_pipeline = CreateComputePipeline(device, DRAWN_INDICES_COMP, sizeof(IndexPush));
        // Without them the world's commands, which hold RoundedOffset, could not be drawn.
        if (!g_test_pipeline.pipeline || !g_place_pipeline.pipeline || !g_index_pipeline.pipeline) {
            return false;
        }
    }
    return static_cast<bool>(g_pipeline.pipeline);
}

void DeviceGone() {
    g_slots.clear();
    g_indices = {};
    g_kept = {};
    g_places = {};
    g_run_draws = {};
}

void Record(vk::CommandBuffer cmd, const Scene::Header& header,
            const SceneRing::Commands& packet_commands, u32 slot_index, u32 frame_slot) {
    const auto& dl = g_device->dispatch;
    g_frame_slots[slot_index] = frame_slot;
    g_recorded_slot = frame_slot;
    Slot& slot = g_slots[frame_slot];
    for (Buffer& buffer : slot.retired) {
        g_memory->Destroy(buffer);
    }
    slot.retired.clear();
    for (std::vector<Segment>& segments : slot.segments) {
        segments.clear();
    }
    u32 draws = 0;
    u64 indices = 0;
    u32 pieces = 0;
    u32 triangles = 0;
    for (u32 l = 0; l < Lists.size(); l++) {
        const List& list = Lists[l];
        const Scene::Command* const commands =
            CommandsOf(packet_commands, list) + FirstOf(header, list);
        for (u32 i = 0; i < CountOf(header, list); i++) {
            const u32 count = IndicesOf(commands[i]);
            if (Tested(l)) {
                pieces += (count / 3 + PieceTriangles - 1) / PieceTriangles;
                triangles += count / 3;
            } else if (count != 0 && count <= list.merged_limit) {
                draws++;
                indices += count;
            }
        }
    }
    slot.piece_count = 0;
    slot.run_count = 0;
    slot.plain_indices = static_cast<u32>(indices);
    slot.tested_triangles = triangles;
    if ((draws != 0 && !Hold(slot.draws, u64{draws} * sizeof(MergedDraw),
                             vk::BufferUsageFlagBits::eStorageBuffer, Placement::Upload)) ||
        (draws + pieces != 0 &&
         !HoldShared(slot, g_indices, (indices + 3ull * triangles) * sizeof(u32),
                     vk::BufferUsageFlagBits::eStorageBuffer |
                         vk::BufferUsageFlagBits::eIndexBuffer))) {
        return;
    }
    if (pieces != 0) {
        ListPieces(slot, header, packet_commands, pieces);
    }
    auto* const out = reinterpret_cast<MergedDraw*>(slot.draws.mapped);
    u32 written = 0;
    u32 merged = 0;
    for (u32 l = 0; l < Lists.size(); l++) {
        if (Tested(l)) {
            continue;
        }
        const Scene::Command* const commands =
            CommandsOf(packet_commands, Lists[l]) + FirstOf(header, Lists[l]);
        std::vector<Segment>& segments = slot.segments[l];
        for (u32 i = 0; i < CountOf(header, Lists[l]); i++) {
            const Scene::Command& command = commands[i];
            const u32 count = IndicesOf(command);
            if (count == 0) {
                continue;
            }
            if (count > Lists[l].merged_limit) {
                segments.push_back({.merged = false,
                                    .first = command.first_index,
                                    .count = count,
                                    .record = command.first_instance});
                continue;
            }
            const u32 window = command.first_instance / WindowRecords * WindowRecords;
            out[written++] = {
                .first_index = command.first_index,
                .index_count = count,
                .merged = merged,
                .record = command.first_instance - window,
            };
            if (segments.empty() || !segments.back().merged || segments.back().record != window) {
                segments.push_back({.merged = true, .first = merged, .count = 0, .record = window});
            }
            segments.back().count += count;
            merged += count;
        }
    }
    if (draws == 0) {
        return;
    }
    const Push push{
        .mesh_indices = Meshes::IndexAddress(),
        .draws = slot.draws.address,
        .merged = g_indices.address,
    };
    // The earlier frames' draws read the merged indices this writes.
    const vk::MemoryBarrier2 earlier_reads{
        .srcStageMask = vk::PipelineStageFlagBits2::eIndexInput,
        .dstStageMask = vk::PipelineStageFlagBits2::eComputeShader,
    };
    cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &earlier_reads}, dl);
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_pipeline.pipeline, dl);
    cmd.pushConstants(g_pipeline.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push), &push,
                      dl);
    cmd.dispatch(draws, 1, 1, dl);
    const vk::MemoryBarrier2 merged_barrier{
        .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eIndexInput,
        .dstAccessMask = vk::AccessFlagBits2::eIndexRead,
    };
    cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &merged_barrier}, dl);
}

void RecordDrawn(vk::CommandBuffer cmd, const Scene::Header& header, u64 address,
                 vk::Extent2D extent) {
    const auto& dl = g_device->dispatch;
    const Slot& slot = g_slots[g_recorded_slot];
    if (slot.run_count == 0) {
        return;
    }
    constexpr auto Compute = vk::PipelineStageFlagBits2::eComputeShader;
    constexpr auto Write = vk::AccessFlagBits2::eShaderStorageWrite;
    constexpr auto Read = vk::AccessFlagBits2::eShaderStorageRead;
    const auto barrier = [&](vk::PipelineStageFlags2 from, vk::AccessFlags2 written,
                             vk::PipelineStageFlags2 to, vk::AccessFlags2 read) {
        const vk::MemoryBarrier2 memory{
            .srcStageMask = from,
            .srcAccessMask = written,
            .dstStageMask = to,
            .dstAccessMask = read,
        };
        cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &memory}, dl);
    };
    const auto dispatch = [&](const Pipeline& pipeline, const auto& push, u32 groups) {
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline.pipeline, dl);
        cmd.pushConstants(pipeline.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push),
                          &push, dl);
        cmd.dispatch(groups, 1, 1, dl);
    };
    // The deformers' vertices are read, and the earlier frames' lists and draws written over.
    barrier(Compute | vk::PipelineStageFlagBits2::eIndexInput |
                vk::PipelineStageFlagBits2::eDrawIndirect,
            Write, Compute, Read | Write);
    const vk::Viewport view = Upscaler::SceneViewport(extent);
    const std::array<float, 2> scale{0.5f * view.width, 0.5f * view.height};
    const std::array<float, 2> middle{view.x + scale[0], view.y + scale[1]};
    const TestPush test{
        .mesh_indices = Meshes::IndexAddress(),
        .pieces = slot.pieces.address,
        .kept = g_kept.address,
        .places = g_places.address,
        .draws = address + Scene::DrawsOffset,
        .view_scale = scale,
        .view_middle = middle,
        .greatest_scale = std::max({scale[0], std::abs(scale[1]), middle[0], middle[1]}),
    };
    dispatch(g_test_pipeline, test, slot.piece_count);
    barrier(Compute, Write, Compute, Read | Write);
    const PlacePush place{
        .places = g_places.address,
        .runs = slot.runs.address,
        .draws = g_run_draws.address,
        .pieces = slot.piece_count,
        .run_count = slot.run_count,
        .first_index = slot.plain_indices,
    };
    dispatch(g_place_pipeline, place, 1);
    barrier(Compute, Write, Compute, Read | Write);
    const IndexPush index{
        .mesh_indices = Meshes::IndexAddress(),
        .pieces = slot.pieces.address,
        .kept = g_kept.address,
        .places = g_places.address,
        .merged = g_indices.address,
        .merged_place = slot.plain_indices,
    };
    dispatch(g_index_pipeline, index, slot.piece_count);
    barrier(Compute, Write,
            vk::PipelineStageFlagBits2::eIndexInput | vk::PipelineStageFlagBits2::eDrawIndirect,
            vk::AccessFlagBits2::eIndexRead | vk::AccessFlagBits2::eIndirectCommandRead);
}

namespace {

// Draws list l's segments as merged for scene ring slot slot_index. With own, the runs first and
// then the draws on their own with own bound.
void DrawSegments(vk::CommandBuffer cmd, u32 l, u32 slot_index, vk::Pipeline own = {}) {
    const auto& dl = g_device->dispatch;
    const Slot& slot = g_slots[g_frame_slots[slot_index]];
    if (Tested(l)) {
        const auto [first, end] = slot.list_runs[l];
        if (slot.run_count == 0 || first == end) {
            return;
        }
        constexpr u32 Stride = sizeof(vk::DrawIndexedIndirectCommand);
        cmd.bindIndexBuffer(g_indices.buffer, 0, vk::IndexType::eUint32, dl);
        cmd.drawIndexedIndirect(g_run_draws.buffer, u64{first} * Stride, end - first, Stride, dl);
        return;
    }
    std::optional<bool> bound;
    const auto draw = [&](const Segment& segment) {
        if (bound != segment.merged) {
            bound = segment.merged;
            if (segment.merged) {
                cmd.bindIndexBuffer(g_indices.buffer, 0, vk::IndexType::eUint32, dl);
            } else {
                cmd.bindIndexBuffer(Meshes::IndexBuffer(), 0, vk::IndexType::eUint16, dl);
            }
        }
        // A draw on its own, whose indices' upper 16 bits are 0, takes its record as its base
        // instance, as a run takes its window's first.
        cmd.drawIndexed(segment.count, 1, segment.first, 0, segment.record, dl);
    };
    if (!own) {
        std::ranges::for_each(slot.segments[l], draw);
        return;
    }
    for (const Segment& segment : slot.segments[l]) {
        if (segment.merged) {
            draw(segment);
        }
    }
    bool own_bound = false;
    for (const Segment& segment : slot.segments[l]) {
        if (!segment.merged) {
            if (!own_bound) {
                own_bound = true;
                cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, own, dl);
            }
            draw(segment);
        }
    }
}

} // namespace

void Draw(vk::CommandBuffer cmd, Scene::DrawList list, u32 slot_index) {
    DrawSegments(
        cmd, static_cast<u32>(std::ranges::find(DrawLists, list, &List::list) - DrawLists.begin()),
        slot_index);
}

void DrawCasters(vk::CommandBuffer cmd, u32 cascade, u32 list, u32 slot_index, vk::Pipeline own) {
    DrawSegments(cmd, static_cast<u32>(DrawLists.size()) + cascade * Scene::CasterLists + list,
                 slot_index, own);
}

} // namespace Gr2Port::MergedDraws
