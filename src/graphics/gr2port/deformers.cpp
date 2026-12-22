// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include "common/logging/log.h"
#include "graphics/gr2port/capture_math.h"
#include "graphics/gr2port/deformers.h"
#include "graphics/gr2port/growable_table.h"
#include "graphics/gr2port/memory.h"
#include "graphics/gr2port/meshes.h"
#include "graphics/gr2port/pipeline.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/shaders/blend_comp.h"
#include "graphics/gr2port/shaders/effector_comp.h"
#include "graphics/gr2port/shaders/skin_comp.h"
#include "graphics/gr2port/shaders/soft_body_comp.h"
#include "graphics/gr2port/shaders/soft_body_write_comp.h"

namespace Gr2Port::Deformers {

namespace {

// Deformed instance: SObj kind at +0xa, shape at +0x10, vertex buffer object at +0x18, handle at
// +0x13c in the gap after the vertex buffer object.
constexpr u64 InstanceKind = 0xa;
constexpr u16 KindDeformed = 0x19;
constexpr u64 InstanceShape = 0x10;
constexpr u64 InstanceVertexBuffer = 0x18;
constexpr u64 InstanceHandle = 0x13c;
// Shape: vertex buffer object at +0x60.
constexpr u64 ShapeVertexBuffer = 0x60;
// Vertex buffer object: stride +0x18, element count +0x1c, vertex count +0x20, the element of
// each semantic from +0x24, and the elements, 4 bytes each, from +0x34.
constexpr u64 VertexStride = 0x18;
constexpr u64 VertexElements = 0x1c;
constexpr u64 VertexCount = 0x20;
constexpr u64 VertexLayout = 0x24;
constexpr u64 VertexElementInfo = 0x34;
constexpr u32 MaxElements = 16;
// An instance unused for this many game frames loses its copy.
constexpr u64 RetireFrames = 600;
// The copies share blocks of device memory: the first, which the renderer creates at its start
// before textures fill the device's memory, then one for each time a copy finds no room, which
// doubles the room. A copy starts at a multiple of CopyAlignment.
constexpr u64 FirstBlockBytes = 16_MB;
constexpr u64 CopyAlignment = 256;
constexpr vk::BufferUsageFlags BlockUsage =
    vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst;
// Render frames after the device had no memory for a block before Grow tries again.
constexpr u64 GrowRetryFrames = 600;
// A cloth instance's state follows its vertex data: a header, then the State's Particle of
// soft_body.glsl per particle.
constexpr u64 StateHeaderBytes = 32;
constexpr u64 ParticleStateBytes = 80;
// The most steps the cloth takes for a packet. A longer time since the last one is a load or a
// pause, not frames the renderer did not reach.
constexpr u32 MostClothSteps = 4;
constexpr u32 GridSlices = 10;
constexpr u64 GridBytes = u64{Scene::GridCells} * Scene::GridEntries * 4;
constexpr u32 LoggedInstances = 4;
// Instances come in chunks, made as the handles run out. A handle is below MostHandles, where the
// stamps of unsupported instances start.
constexpr u32 ChunkInstances = 4096;
constexpr u32 MostHandles = 0x80000000u;

using Capture::Load;

u64 Aligned(u64 bytes) {
    return (bytes + CopyAlignment - 1) & ~(CopyAlignment - 1);
}

void Stamp(VAddr object, u32 value) {
    std::memcpy(reinterpret_cast<void*>(object + InstanceHandle), &value, sizeof(value));
}

// The handle field of an instance whose layout is not its shape's: at or above MostHandles and
// derived from the shape, so that a later instance of another shape at the address is checked.
u32 UnsupportedStamp(VAddr shape) {
    return 0x80000000u | static_cast<u32>(shape >> 4);
}

struct Instance {
    std::atomic<VAddr> object{0};
    std::atomic<VAddr> shape{0};
    // The last game frame the capture used the instance.
    std::atomic<u64> used{0};
    // Written by the capture before it publishes object.
    const Meshes::Mesh* mesh = nullptr;
    Copy copy;
};

struct Range {
    u32 block = 0;
    u64 offset = 0;
    u64 size = 0;
};

struct Block {
    Buffer buffer;
    // Offset to size.
    std::map<u64, u64> free;
};

// Guards the handle lists, the chunks' ranges, the blocks and the room the copies want.
std::mutex g_mutex;
std::vector<u32> g_free;
u32 g_unused = 0;
std::vector<u32> g_pending;
std::vector<Block> g_blocks;
u64 g_block_bytes = 0;
// The largest copy that found no room since Grow last ran.
u64 g_wanted = 0;
// Grown by the capture under g_mutex; Get reads the instances without it.
GrowableTable<Instance, ChunkInstances> g_instances;
GrowableTable<Range, ChunkInstances> g_ranges;
std::atomic<u32> g_unsupported{0};
std::atomic<u32> g_no_room{0};
std::atomic<u32> g_refused{0};

// Render thread only.
struct Retiring {
    u32 handle;
    // The last frame that can draw the copy.
    u64 frame;
};
const Device* g_device = nullptr;
Pipeline g_skin;
// The push constants of soft_body.glsl.
struct ClothPush {
    u64 jobs;
    u64 effectors;
    u64 grid;
    u32 frame;
    float step_at;
    u32 last_pass;
    float shown;
};
// blend.comp, and the blended vertices it writes, whose address the capture gives the outlines.
struct BlendPush {
    u64 jobs;
    u64 blended;
    u32 count;
    u32 vertices;
};
Pipeline g_blend;
Buffer g_blended;
u32 g_blended_room = 0;
std::atomic<u64> g_blended_address{0};
// The buffers of blended vertices that a larger one replaced, which packets taken before may name,
// and the render frame that drew the first packet naming the larger one, 0 before it.
Memory* g_memory = nullptr;
std::vector<Buffer> g_old_blended;
u64 g_blended_named = 0;
u64 g_frame = 0;
Pipeline g_effector;
Pipeline g_soft_body;
Pipeline g_soft_body_write;
u64 g_grow_retry = 0;
Buffer g_grid;
std::vector<u32> g_live;
std::vector<Retiring> g_retiring;
Stats g_stats{};
u32 g_logged = 0;

bool Allocate(Range& range) {
    for (u32 block = 0; block < g_blocks.size(); block++) {
        std::map<u64, u64>& free = g_blocks[block].free;
        for (auto it = free.begin(); it != free.end(); ++it) {
            if (it->second < range.size) {
                continue;
            }
            range.block = block;
            range.offset = it->first;
            const u64 left = it->second - range.size;
            free.erase(it);
            if (left != 0) {
                free.emplace(range.offset + range.size, left);
            }
            return true;
        }
    }
    return false;
}

void Release(const Range& range) {
    std::map<u64, u64>& free = g_blocks[range.block].free;
    auto [it, inserted] = free.emplace(range.offset, range.size);
    const auto next = std::next(it);
    if (next != free.end() && it->first + it->second == next->first) {
        it->second += next->second;
        free.erase(next);
    }
    if (it != free.begin()) {
        const auto previous = std::prev(it);
        if (previous->first + previous->second == it->first) {
            previous->second += it->second;
            free.erase(it);
        }
    }
}

// A deformed instance copies its shape's vertex buffer: same stride, vertex count and elements.
bool SameLayout(VAddr vertex_buffer, VAddr shape, const Meshes::Mesh& mesh) {
    const VAddr own = shape + ShapeVertexBuffer;
    const u32 elements = Load<u16>(vertex_buffer + VertexElements);
    const u32 vertices = Load<u32>(vertex_buffer + VertexCount);
    if (Load<u16>(vertex_buffer + VertexStride) != mesh.stride ||
        elements != Load<u16>(own + VertexElements) || elements > MaxElements ||
        vertices != Load<u32>(own + VertexCount) ||
        u64{vertices} * mesh.stride > mesh.vertex_bytes) {
        return false;
    }
    return std::memcmp(reinterpret_cast<const void*>(vertex_buffer + VertexLayout),
                       reinterpret_cast<const void*>(own + VertexLayout),
                       VertexElementInfo - VertexLayout + 4 * elements) == 0;
}

u64 VertexBytes(const Meshes::Mesh& mesh) {
    return Aligned(mesh.vertex_bytes);
}

u64 StateBytes(const Meshes::Mesh& mesh, u64 state_bytes) {
    return mesh.particle_count != 0
               ? Aligned(StateHeaderBytes + u64{mesh.particle_count} * ParticleStateBytes)
               : Aligned(state_bytes);
}

// Gives an instance its copy at once: the frame being captured can already use it, because the
// render thread fills the copy before it runs that frame's jobs and draws.
Copy Register(VAddr object, VAddr vertex_buffer, VAddr shape, const Meshes::Mesh& mesh, u64 frame,
              u64 extra_state_bytes) {
    if (Load<u16>(object + InstanceKind) != KindDeformed ||
        Load<VAddr>(object + InstanceShape) != shape || !SameLayout(vertex_buffer, shape, mesh)) {
        Stamp(object, UnsupportedStamp(shape));
        g_unsupported.fetch_add(1, std::memory_order_relaxed);
        return {};
    }
    const u64 vertex_bytes = VertexBytes(mesh);
    const u64 state_bytes = StateBytes(mesh, extra_state_bytes);
    Range range{.size = vertex_bytes + state_bytes};
    std::scoped_lock lock{g_mutex};
    if (g_free.empty() && g_unused == MostHandles) {
        return {};
    }
    if (!Allocate(range)) {
        g_no_room.fetch_add(1, std::memory_order_relaxed);
        g_refused.fetch_add(1, std::memory_order_relaxed);
        g_wanted = std::max(g_wanted, range.size);
        return {};
    }
    u32 handle = MostHandles;
    if (!g_free.empty()) {
        handle = g_free.back();
        g_free.pop_back();
    } else {
        handle = g_unused++;
        g_ranges.Grow(g_unused);
        g_instances.Grow(g_unused);
    }
    g_ranges[handle] = range;
    const u64 address = g_blocks[range.block].buffer.address + range.offset;
    Instance& instance = g_instances[handle];
    instance.mesh = &mesh;
    instance.copy = {
        .vertices = address,
        .state = state_bytes != 0 ? address + vertex_bytes : 0,
    };
    instance.shape.store(shape, std::memory_order_relaxed);
    instance.used.store(frame, std::memory_order_relaxed);
    instance.object.store(object, std::memory_order_release);
    Stamp(object, handle);
    g_pending.push_back(handle);
    return instance.copy;
}

bool Unused(const Instance& instance, u64 game_frame) {
    return instance.used.load(std::memory_order_relaxed) + RetireFrames < game_frame;
}

void Retire(u64 frame, u64 completed, u64 game_frame) {
    // The packet of this frame, or the one the capture is writing, which the next frame takes at
    // the latest, can still draw a copy.
    std::erase_if(g_live, [frame, game_frame](u32 handle) {
        Instance& instance = g_instances[handle];
        if (!Unused(instance, game_frame)) {
            return false;
        }
        instance.object.store(0, std::memory_order_release);
        g_retiring.push_back({handle, frame + 1});
        g_stats.retired++;
        return true;
    });
    std::erase_if(g_retiring, [completed](const Retiring& r) {
        if (completed < r.frame) {
            return false;
        }
        std::scoped_lock lock{g_mutex};
        Range& range = g_ranges[r.handle];
        g_stats.resident_bytes -= range.size;
        g_stats.instances--;
        Release(range);
        range = {};
        g_free.push_back(r.handle);
        return true;
    });
}

} // namespace

Copy Get(VAddr vertex_buffer, VAddr shape, const Meshes::Mesh& mesh, u64 frame, u64 state_bytes) {
    const VAddr object = vertex_buffer - InstanceVertexBuffer;
    const u32 handle = Load<u32>(object + InstanceHandle);
    if (handle < g_instances.Size()) {
        Instance& instance = g_instances[handle];
        if (instance.object.load(std::memory_order_acquire) == object &&
            instance.shape.load(std::memory_order_relaxed) == shape) {
            instance.used.store(frame, std::memory_order_relaxed);
            return instance.copy;
        }
    } else if (handle == UnsupportedStamp(shape)) {
        return {};
    }
    return Register(object, vertex_buffer, shape, mesh, frame, state_bytes);
}

bool Start(const Device& device, Memory& memory) {
    g_device = &device;
    g_memory = &memory;
    g_skin = CreateComputePipeline(device, SKIN_COMP, sizeof(u64));
    // The experimental speedups blend the outlines' bones once a frame.
    if (Settings::Speedups()) {
        g_blend = CreateComputePipeline(device, BLEND_COMP, sizeof(BlendPush));
        g_blended_room = Scene::StartRoom.blended_vertices;
        g_blended = memory.CreateBuffer(u64{g_blended_room} * Scene::BlendedVertexBytes,
                                        vk::BufferUsageFlagBits::eStorageBuffer, Placement::Device);
        if (g_blend.pipeline && g_blended.buffer) {
            g_blended_address.store(g_blended.address, std::memory_order_release);
        }
    }
    g_effector = CreateComputePipeline(device, EFFECTOR_COMP, sizeof(ClothPush));
    g_soft_body = CreateComputePipeline(device, SOFT_BODY_COMP, sizeof(ClothPush));
    g_soft_body_write = CreateComputePipeline(device, SOFT_BODY_WRITE_COMP, sizeof(ClothPush));
    const Buffer first = memory.CreateBuffer(FirstBlockBytes, BlockUsage, Placement::Device);
    if (first.buffer) {
        std::scoped_lock lock{g_mutex};
        g_blocks.push_back({first, {{0, FirstBlockBytes}}});
        g_block_bytes = FirstBlockBytes;
    }
    g_grid =
        memory.CreateBuffer(GridBytes, vk::BufferUsageFlagBits::eStorageBuffer, Placement::Device);
    return g_skin.pipeline && g_effector.pipeline && g_soft_body.pipeline &&
           g_soft_body_write.pipeline && first.buffer && g_grid.buffer;
}

void DeviceGone() {
    {
        std::scoped_lock lock{g_mutex};
        g_free.clear();
        g_unused = 0;
        g_pending.clear();
        g_blocks.clear();
        g_block_bytes = 0;
        g_wanted = 0;
        for (u32 handle = 0; handle < g_instances.Size(); handle++) {
            g_instances[handle].object.store(0, std::memory_order_release);
        }
    }
    g_refused.store(0, std::memory_order_relaxed);
    g_grow_retry = 0;
    g_blended_address.store(0, std::memory_order_release);
    g_old_blended.clear();
    g_blended_named = 0;
    g_live.clear();
    g_retiring.clear();
    g_stats = {};
}

void Update(vk::CommandBuffer cmd, u64 frame, u64 completed, u64 game_frame) {
    const auto& dl = g_device->dispatch;
    Retire(frame, completed, game_frame);
    g_frame = frame;
    if (g_blended_named != 0 && completed >= g_blended_named) {
        for (Buffer& old : g_old_blended) {
            g_memory->Destroy(old);
        }
        g_old_blended.clear();
        g_blended_named = 0;
    }
    std::vector<u32> created;
    {
        std::scoped_lock lock{g_mutex};
        created.swap(g_pending);
    }
    if (created.empty()) {
        return;
    }
    // The mesh's own upload can be in this command buffer.
    const vk::MemoryBarrier2 uploaded{
        .srcStageMask = vk::PipelineStageFlagBits2::eCopy,
        .srcAccessMask = vk::AccessFlagBits2::eTransferWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eCopy,
        .dstAccessMask = vk::AccessFlagBits2::eTransferRead,
    };
    cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &uploaded}, dl);
    for (const u32 handle : created) {
        Instance& instance = g_instances[handle];
        const Meshes::Mesh& mesh = *instance.mesh;
        const Range range = g_ranges[handle];
        const vk::Buffer block = g_blocks[range.block].buffer.buffer;
        g_stats.instances++;
        g_stats.resident_bytes += range.size;
        // An instance whose mesh was unloaded since the capture has nothing to copy, and the
        // game no longer draws it.
        if (!mesh.ready.load(std::memory_order_acquire) ||
            mesh.shape.load(std::memory_order_relaxed) !=
                instance.shape.load(std::memory_order_relaxed)) {
            instance.object.store(0, std::memory_order_release);
            g_retiring.push_back({handle, frame + 1});
            continue;
        }
        Meshes::CopyVertices(cmd, mesh, block, range.offset);
        const u64 state_bytes = range.size - VertexBytes(mesh);
        if (state_bytes != 0) {
            // No particle holds a position yet: the simulate pass resets them.
            cmd.fillBuffer(block, range.offset + VertexBytes(mesh),
                           mesh.particle_count != 0 ? StateHeaderBytes : state_bytes, 0, dl);
        }
        if (g_logged < LoggedInstances) {
            g_logged++;
            LOG_INFO(Render_Vulkan,
                     "GR2port: deformed instance {:#x} of shape {:#x}: {} bytes of {} a vertex",
                     instance.object.load(std::memory_order_relaxed),
                     instance.shape.load(std::memory_order_relaxed), mesh.vertex_bytes,
                     mesh.stride);
        }
        g_live.push_back(handle);
    }
    const vk::MemoryBarrier2 copied{
        .srcStageMask = vk::PipelineStageFlagBits2::eCopy | vk::PipelineStageFlagBits2::eClear,
        .srcAccessMask = vk::AccessFlagBits2::eTransferWrite,
        .dstStageMask =
            vk::PipelineStageFlagBits2::eComputeShader | vk::PipelineStageFlagBits2::eVertexShader,
        .dstAccessMask =
            vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
    };
    cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &copied}, dl);
}

void Record(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, float game_step) {
    const bool skins = header.skin_jobs != 0 && header.skin_jobs <= header.room.skin_jobs;
    const bool blends = header.blend_jobs != 0 && header.blend_jobs <= header.room.blend_jobs &&
                        header.blended_base != 0;
    const bool cloth =
        header.soft_body_jobs != 0 && header.soft_body_jobs <= header.room.soft_body_jobs;
    // Packets taken from here on name this buffer, and the ones before it are done once this
    // frame is.
    if (header.blended_base == g_blended.address && !g_old_blended.empty() &&
        g_blended_named == 0) {
        g_blended_named = g_frame;
    }
    const bool grid = cloth || header.grass != 0 || header.branch_jobs != 0;
    if (!skins && !blends && !grid) {
        return;
    }
    const auto& dl = g_device->dispatch;
    // The vertex shaders of earlier frames read the copies the jobs write; the passes of earlier
    // frames read the grid and wrote the states.
    const vk::MemoryBarrier2 drawn{
        .srcStageMask =
            vk::PipelineStageFlagBits2::eVertexShader | vk::PipelineStageFlagBits2::eComputeShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .dstAccessMask =
            vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
    };
    const vk::MemoryBarrier2 computed{
        .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .dstAccessMask =
            vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
    };
    cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &drawn}, dl);
    const double whole_time = std::floor(header.game_time);
    ClothPush cloth_push{
        .jobs = address + Scene::SoftBodyJobsOffset(header.room),
        .effectors = address + Scene::EffectorsOffset,
        .grid = g_grid.address,
        .frame = static_cast<u32>(g_frame),
        .shown =
            header.whole_frames != 0 ? 1.0f : static_cast<float>(header.game_time - whole_time),
    };
    const auto bind = [&](const Pipeline& pipeline) {
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline.pipeline, dl);
        cmd.pushConstants(pipeline.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(cloth_push),
                          &cloth_push, dl);
    };
    if (grid) {
        bind(g_effector);
        cmd.dispatch(1, 1, GridSlices, dl);
    }
    if (skins) {
        const u64 jobs = address + Scene::SkinJobsOffset(header.room);
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_skin.pipeline, dl);
        cmd.pushConstants(g_skin.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(jobs), &jobs,
                          dl);
        cmd.dispatch(header.skin_groups, header.skin_jobs, 1, dl);
    }
    if (blends) {
        const BlendPush blend_push{
            .jobs = address + Scene::BlendJobsOffset(header.room),
            .blended = header.blended_base,
            .count = header.blend_jobs,
            .vertices = header.blended_vertices,
        };
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_blend.pipeline, dl);
        cmd.pushConstants(g_blend.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(blend_push),
                          &blend_push, dl);
        cmd.dispatch((header.blended_vertices + 63) / 64, 1, 1, dl);
    }
    if (cloth) {
        const double last_time = header.game_time - game_step;
        const u32 steps = static_cast<u32>(
            std::min(whole_time - std::floor(last_time), static_cast<double>(MostClothSteps)));
        // A packet without a step still takes the particles' anchors.
        const u32 passes = std::max(steps, 1u);
        for (u32 pass = 0; pass < passes; pass++) {
            const double step_time = whole_time - (passes - 1 - pass);
            cloth_push.step_at =
                steps != 0 ? static_cast<float>((step_time - last_time) / game_step) : -1.0f;
            cloth_push.last_pass = pass + 1 == passes;
            cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &computed}, dl);
            bind(g_soft_body);
            cmd.dispatch(header.soft_body_groups, header.soft_body_jobs, 1, dl);
        }
        cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &computed}, dl);
        bind(g_soft_body_write);
        cmd.dispatch(header.write_groups, header.soft_body_jobs, 1, dl);
    }
    const vk::MemoryBarrier2 skinned{
        .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eVertexShader,
        .dstAccessMask = vk::AccessFlagBits2::eShaderStorageRead,
    };
    cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &skinned}, dl);
}

u64 GridAddress() {
    return g_grid.address;
}

u64 BlendedAddress() {
    return g_blended_address.load(std::memory_order_acquire);
}

bool HoldBlended(u32 vertices) {
    if (!g_blend.pipeline || !g_blended.buffer || vertices <= g_blended_room) {
        return true;
    }
    Buffer grown =
        g_memory->CreateBuffer(u64{vertices} * Scene::BlendedVertexBytes,
                               vk::BufferUsageFlagBits::eStorageBuffer, Placement::Device);
    if (!grown.buffer) {
        g_memory->Destroy(grown);
        return false;
    }
    g_old_blended.push_back(g_blended);
    g_blended_named = 0;
    g_blended = grown;
    g_blended_room = vertices;
    g_blended_address.store(g_blended.address, std::memory_order_release);
    LOG_INFO(Render_Vulkan, "GR2port: the blended vertices grew to {}", vertices);
    return true;
}

u32 TakeRefused() {
    return g_refused.exchange(0, std::memory_order_relaxed);
}

void Grow(u64 frame) {
    u64 wanted = 0;
    u64 bytes = 0;
    {
        std::scoped_lock lock{g_mutex};
        if (g_wanted == 0 || g_blocks.empty() || frame < g_grow_retry) {
            return;
        }
        wanted = g_wanted;
        bytes = std::max(g_block_bytes, Aligned(wanted));
    }
    Buffer block = g_memory->CreateBuffer(bytes, BlockUsage, Placement::Device);
    if (!block.buffer) {
        g_memory->Destroy(block);
        g_grow_retry = frame + GrowRetryFrames;
        return;
    }
    std::scoped_lock lock{g_mutex};
    g_blocks.push_back({block, {{0, bytes}}});
    g_block_bytes += bytes;
    if (g_wanted <= wanted) {
        g_wanted = 0;
    }
    LOG_INFO(Render_Vulkan,
             "GR2port: the deformed instances' copies grew to {} MB in {} blocks for one of {} "
             "bytes",
             g_block_bytes >> 20, g_blocks.size(), wanted);
}

Stats TakeStats() {
    Stats stats = g_stats;
    {
        std::scoped_lock lock{g_mutex};
        stats.block_bytes = g_block_bytes;
        stats.blocks = static_cast<u32>(g_blocks.size());
    }
    stats.unsupported = g_unsupported.exchange(0, std::memory_order_relaxed);
    stats.pending = g_no_room.exchange(0, std::memory_order_relaxed);
    g_stats.retired = 0;
    return stats;
}

} // namespace Gr2Port::Deformers
