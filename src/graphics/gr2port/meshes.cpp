// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <chrono>
#include <cstring>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "common/logging/log.h"
#include "graphics/gr2port/capture_math.h"
#include "graphics/gr2port/growable_table.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/memory.h"
#include "graphics/gr2port/mesh_data.h"
#include "graphics/gr2port/meshes.h"
#include "graphics/gr2port/scene_ring.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/textures.h"

namespace Gr2Port::Meshes {

namespace {

// The .gfx builder FUN_01447990 returns the model; the model unload FUN_01451980 takes a pointer
// to the model in rsi.
constexpr Hooks::Entry Builder{0x1447990, 6, Hooks::FramePrologue};
constexpr Hooks::Entry Unload{0x1451980, 6, Hooks::FramePrologue};

// Model: shape entries of 0x50 bytes at *(model + 0xb0) + *(model + 0xbc), count at +0xb8, the
// shape pointer first in each.
constexpr u64 ModelBlock = 0xb0;
constexpr u64 ModelShapeCount = 0xb8;
constexpr u64 ModelShapeOffset = 0xbc;
constexpr u64 ShapeEntrySize = 0x50;
// Shape: SObj kind at +0xa.
constexpr u64 ShapeKind = 0xa;
constexpr u16 KindShape = 6;
constexpr u64 ShapeHandle = 0x184;

constexpr u64 UploadBudget = 64_MB;
constexpr u32 LoggedUploads = 8;
constexpr u32 LoggedCloth = 4;
// The shared index buffer starts with room for 64M indices, or 48M when the GPU's budget is small,
// and doubles when full.
constexpr u64 IndexCapacity = 64ull << 20;
constexpr u64 SmallIndexCapacity = 48ull << 20;
constexpr u64 SmallBudget = 3_GB;
// While the textures are squeezed, a static mesh no draw has asked for in EvictSeconds gives its
// memory back; the collector looks every ScanFrames frames and evicts at most EvictsPerScan.
constexpr u32 EvictSeconds = 60;
constexpr u64 ScanFrames = 64;
constexpr u32 EvictsPerScan = 256;
// Compact: the most bytes moved and the handles looked at a frame, and the frames that can still
// draw a mesh from its old place, as long as a texture's old image lives.
constexpr u64 MovedBytes = 1_MB;
constexpr u32 ScannedMeshes = 1024;
constexpr u64 MovedFrames = SceneRing::Slots + 2;
// CompactIndices: the free room left past the held indices, and the least a shrink must free.
constexpr u32 IndexSlack = 2u << 20;
constexpr u32 IndexShrink = 8u << 20;
constexpr vk::BufferUsageFlags VertexUsage = vk::BufferUsageFlagBits::eStorageBuffer |
                                             vk::BufferUsageFlagBits::eTransferSrc |
                                             vk::BufferUsageFlagBits::eTransferDst;
// Mesh::eviction.
constexpr u8 Kept = 0;
constexpr u8 Evicting = 1;
constexpr u8 Evicted = 2;
constexpr u8 Rescued = 3;

// Meshes come in chunks, made as the handles run out. A shape's handle field holds MostHandles
// when it has none.
constexpr u32 ChunkMeshes = 4096;
constexpr u32 MostHandles = 0x80000000u;

// Grown under g_mutex; draws read the meshes without it.
GrowableTable<Mesh, ChunkMeshes> g_meshes;

// Guards the handle lists and the reads of game memory that unloads free.
std::mutex g_mutex;
std::vector<u32> g_free;
u32 g_unused = 0;
std::deque<u32> g_pending;
std::vector<u32> g_unloaded;

// Render thread only.
// The bytes of a vertex's rounded position, and whether the meshes hold them.
constexpr u32 RoundedPositionBytes = 6;
bool g_rounded = false;

struct Resident {
    Buffer vertices;
    u32 first_index = 0;
    u32 indices = 0;
    bool skinned = false;
    bool cloth = false;
    // Mesh::chunk_tree and Mesh::shadow_chunks, which live as long as the mesh's buffers.
    std::unique_ptr<ChunkBox[]> chunk_tree;
    std::unique_ptr<ShadowChunk[]> shadow_chunks;
};
struct Retiring {
    u32 handle;
    // The last frame that can draw the mesh.
    u64 frame;
};
struct Staging {
    Buffer buffer;
    u64 frame;
};
// A range of the shared index buffer that a move left, freed once no frame can draw from it.
struct IndexRetiring {
    u32 first;
    u32 count;
    u64 frame;
};
struct Eviction {
    u32 handle;
    // The last frame that can draw the mesh, and the memory it held then.
    u64 frame;
    VmaAllocation allocation;
};
const Device* g_device = nullptr;
Memory* g_memory = nullptr;
Buffer g_index_buffer;
std::map<u32, u32> g_free_indices;
GrowableTable<Resident, ChunkMeshes> g_resident;
std::vector<Retiring> g_retiring;
std::vector<Staging> g_staging;
Stats g_stats{};
std::vector<Eviction> g_evictions;
// Compact's drain, its meshes still to move, and the handles still to look at for more.
u32 g_drains = 0;
std::vector<u32> g_moving;
u32 g_scanned = 0;
u32 g_scan_end = 0;
// The meshes whose indices move down, highest last, and the ranges the moves left.
std::vector<u32> g_index_moving;
std::vector<IndexRetiring> g_index_retiring;
// The shared index buffer's first size, which a shrunk buffer grows back to first.
u64 g_first_capacity = 0;
// Seconds since the start, which draws stamp into the meshes they ask for.
std::atomic<u32> g_seconds{0};
const auto g_start = std::chrono::steady_clock::now();

bool AllocateIndices(u32 count, u32& first) {
    if (count == 0) {
        first = 0;
        return true;
    }
    for (auto it = g_free_indices.begin(); it != g_free_indices.end(); ++it) {
        if (it->second < count) {
            continue;
        }
        first = it->first;
        const u32 left = it->second - count;
        g_free_indices.erase(it);
        if (left != 0) {
            g_free_indices.emplace(first + count, left);
        }
        g_stats.indices_held += count;
        return true;
    }
    return false;
}

void FreeIndices(u32 first, u32 count) {
    if (count == 0) {
        return;
    }
    g_stats.indices_held -= count;
    auto [it, inserted] = g_free_indices.emplace(first, count);
    const auto next = std::next(it);
    if (next != g_free_indices.end() && it->first + it->second == next->first) {
        it->second += next->second;
        g_free_indices.erase(next);
    }
    if (it != g_free_indices.begin()) {
        const auto previous = std::prev(it);
        if (previous->first + previous->second == it->first) {
            previous->second += it->second;
            g_free_indices.erase(it);
        }
    }
}

Buffer CreateIndexBuffer(u64 capacity) {
    return g_memory->CreateBuffer(2 * capacity,
                                  vk::BufferUsageFlagBits::eIndexBuffer |
                                      vk::BufferUsageFlagBits::eTransferSrc |
                                      vk::BufferUsageFlagBits::eTransferDst,
                                  Placement::Device);
}

// Doubles the shared index buffer, or more for a mesh larger than it, copying its indices over in
// cmd; the old buffer goes once this frame has run. False while device memory has no room for it.
bool GrowIndices(vk::CommandBuffer cmd, u64 frame, u32 count) {
    const u64 old_capacity = g_stats.index_capacity;
    const u64 capacity =
        std::max(old_capacity < g_first_capacity ? g_first_capacity : 2 * old_capacity,
                 old_capacity + count);
    if (capacity > std::numeric_limits<u32>::max() || !g_memory->Reserve(2 * capacity)) {
        return false;
    }
    Buffer grown = CreateIndexBuffer(capacity);
    if (!grown.buffer) {
        return false;
    }
    const auto& dl = g_device->dispatch;
    // Copies into the old buffer, of this frame and the frames before, land first.
    GlobalBarrier(*g_device, cmd, vk::PipelineStageFlagBits2::eCopy,
                  vk::AccessFlagBits2::eTransferWrite, vk::PipelineStageFlagBits2::eCopy,
                  vk::AccessFlagBits2::eTransferRead);
    const vk::BufferCopy copy{.size = 2 * old_capacity};
    cmd.copyBuffer(g_index_buffer.buffer, grown.buffer, copy, dl);
    // The copy lands before later uploads write into the new buffer and before draws read it.
    GlobalBarrier(
        *g_device, cmd, vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite,
        vk::PipelineStageFlagBits2::eCopy | vk::PipelineStageFlagBits2::eIndexInput |
            vk::PipelineStageFlagBits2::eVertexShader | vk::PipelineStageFlagBits2::eComputeShader,
        vk::AccessFlagBits2::eTransferWrite | vk::AccessFlagBits2::eIndexRead |
            vk::AccessFlagBits2::eShaderStorageRead);
    g_staging.push_back({.buffer = g_index_buffer, .frame = frame});
    g_index_buffer = grown;
    // The new end joins the free ranges as a freed range does.
    g_stats.indices_held += capacity - old_capacity;
    FreeIndices(static_cast<u32>(old_capacity), static_cast<u32>(capacity - old_capacity));
    g_stats.index_capacity = capacity;
    LOG_INFO(Render_Vulkan, "GR2port: the shared index buffer grew to {} million indices",
             capacity >> 20);
    return true;
}

template <typename F>
void ForEachShape(VAddr model, F&& f) {
    const VAddr block = Load<VAddr>(model + ModelBlock);
    const u32 count = Load<u32>(model + ModelShapeCount);
    const s32 offset = Load<s32>(model + ModelShapeOffset);
    if (block == 0) {
        return;
    }
    for (u32 i = 0; i < count; i++) {
        const VAddr shape = Load<VAddr>(block + offset + i * ShapeEntrySize);
        if (shape != 0 && Load<u16>(shape + ShapeKind) == KindShape) {
            f(shape);
        }
    }
}

u32 g_missed_unloads = 0;
u32 g_lost_handles = 0;

// Unloads the mesh of handle if it is shape's; false when it is not. With g_mutex held.
bool Drop(VAddr shape, u32 handle) {
    if (handle >= g_meshes.Size() ||
        g_meshes[handle].shape.load(std::memory_order_relaxed) != shape) {
        return false;
    }
    g_meshes[handle].ready.store(false, std::memory_order_relaxed);
    g_meshes[handle].shape.store(0, std::memory_order_release);
    g_unloaded.push_back(handle);
    return true;
}

void PS4_SYSV_ABI OnBuilt(u32, const Hooks::Arguments*, u64 model) {
    if (model == 0) {
        return;
    }
    std::scoped_lock lock{g_mutex};
    ForEachShape(model, [](VAddr shape) {
        // The handle field starts as heap contents, which can be the handle of an earlier
        // shape at this address.
        if (Drop(shape, Load<u32>(shape + ShapeHandle))) {
            g_missed_unloads++;
        }
        u32 handle = MostHandles;
        if (!g_free.empty()) {
            handle = g_free.back();
            g_free.pop_back();
        } else if (g_unused < MostHandles) {
            handle = g_unused++;
            g_resident.Grow(g_unused);
            g_meshes.Grow(g_unused);
            g_meshes[handle].handle = handle;
        }
        std::memcpy(reinterpret_cast<void*>(shape + ShapeHandle), &handle, sizeof(handle));
        if (handle == MostHandles) {
            return;
        }
        g_meshes[handle].ready.store(false, std::memory_order_relaxed);
        g_meshes[handle].eviction.store(Kept, std::memory_order_relaxed);
        g_meshes[handle].used.store(g_seconds.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
        g_meshes[handle].shape.store(shape, std::memory_order_release);
        g_pending.push_back(handle);
    });
}

void PS4_SYSV_ABI OnUnload(u32, const Hooks::Registers* registers, u64) {
    const VAddr model = Load<VAddr>(registers->rsi);
    if (model == 0) {
        return;
    }
    std::scoped_lock lock{g_mutex};
    ForEachShape(model, [](VAddr shape) {
        const u32 handle = Load<u32>(shape + ShapeHandle);
        if (!Drop(shape, handle) && handle != MostHandles) {
            g_lost_handles++;
        }
    });
}

void Retire(u64 frame, u64 completed) {
    std::vector<u32> unloaded;
    {
        std::scoped_lock lock{g_mutex};
        unloaded.swap(g_unloaded);
    }
    // This frame's packet, or the next frame's, can still draw the mesh.
    for (const u32 handle : unloaded) {
        g_retiring.push_back({handle, frame + 1});
    }
    std::erase_if(g_retiring, [completed](const Retiring& r) {
        if (completed < r.frame) {
            return false;
        }
        Resident& resident = g_resident[r.handle];
        if (resident.vertices.allocation != nullptr) {
            g_stats.resident_bytes -= resident.vertices.size + 2ull * resident.indices;
            g_memory->Destroy(resident.vertices);
            FreeIndices(resident.first_index, resident.indices);
            g_stats.meshes--;
            g_stats.skinned -= resident.skinned;
            g_stats.cloth -= resident.cloth;
        }
        resident = {};
        std::scoped_lock lock{g_mutex};
        g_free.push_back(r.handle);
        return true;
    });
    // An evicted mesh goes once no frame can draw it, unless a draw wanted it again meanwhile.
    std::erase_if(g_evictions, [completed](const Eviction& e) {
        if (completed < e.frame) {
            return false;
        }
        Mesh& mesh = g_meshes[e.handle];
        Resident& resident = g_resident[e.handle];
        u8 state = Evicting;
        if (resident.vertices.allocation != e.allocation) {
            return true;
        }
        if (!mesh.eviction.compare_exchange_strong(state, Evicted, std::memory_order_acq_rel)) {
            if (state == Rescued) {
                mesh.eviction.store(Kept, std::memory_order_relaxed);
                mesh.ready.store(true, std::memory_order_release);
            }
            return true;
        }
        g_stats.resident_bytes -= resident.vertices.size + 2ull * resident.indices;
        g_memory->Destroy(resident.vertices);
        FreeIndices(resident.first_index, resident.indices);
        g_stats.meshes--;
        resident = {};
        return true;
    });
    std::erase_if(g_staging, [completed](Staging& s) {
        if (s.frame > completed) {
            return false;
        }
        g_memory->Destroy(s.buffer);
        return true;
    });
    std::erase_if(g_index_retiring, [completed](const IndexRetiring& r) {
        if (r.frame > completed) {
            return false;
        }
        FreeIndices(r.first, r.count);
        return true;
    });
}

// Evicts static meshes that no draw has asked for in EvictSeconds, at most EvictsPerScan of them.
void EvictUnused(u64 frame, u32 seconds) {
    u32 evicts = 0;
    const u32 high = [] {
        std::scoped_lock lock{g_mutex};
        return g_unused;
    }();
    for (u32 handle = 0; handle < high && evicts < EvictsPerScan; handle++) {
        Mesh& mesh = g_meshes[handle];
        const Resident& resident = g_resident[handle];
        if (!mesh.ready.load(std::memory_order_relaxed) || resident.skinned || resident.cloth ||
            resident.vertices.allocation == nullptr ||
            seconds - mesh.used.load(std::memory_order_relaxed) < EvictSeconds) {
            continue;
        }
        mesh.ready.store(false, std::memory_order_relaxed);
        mesh.eviction.store(Evicting, std::memory_order_release);
        // The packet of this frame, or the one the capture is writing, can still draw it.
        g_evictions.push_back({handle, frame + 1, resident.vertices.allocation});
        evicts++;
    }
}

} // namespace

bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    const Hooks::Result built =
        Hooks::ObserveReturn(module_base, Builder, c, capacity, &OnBuilt, 0);
    const Hooks::Result unload =
        Hooks::ObserveEntry(module_base, Unload, c, capacity, &OnUnload, 0);
    if (!Hooks::Hooked(built) || !Hooks::Hooked(unload)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the mesh builder or unload is not the expected code");
        return false;
    }
    return true;
}

void CopyVertices(vk::CommandBuffer cmd, const Mesh& mesh, vk::Buffer destination, u64 offset) {
    const Resident& resident = g_resident[mesh.handle];
    const vk::BufferCopy copy{.dstOffset = offset, .size = mesh.vertex_bytes};
    cmd.copyBuffer(resident.vertices.buffer, destination, copy, g_device->dispatch);
}

const Mesh* Get(VAddr shape) {
    const u32 handle = Load<u32>(shape + ShapeHandle);
    if (handle >= g_meshes.Size()) {
        return nullptr;
    }
    Mesh& mesh = g_meshes[handle];
    if (mesh.shape.load(std::memory_order_relaxed) != shape) {
        return nullptr;
    }
    const u32 seconds = g_seconds.load(std::memory_order_relaxed);
    if (mesh.used.load(std::memory_order_relaxed) != seconds) {
        mesh.used.store(seconds, std::memory_order_relaxed);
    }
    if (mesh.ready.load(std::memory_order_acquire)) {
        return &mesh;
    }
    // A draw wants an evicted mesh: keep one being evicted, and upload one evicted again.
    u8 state = Evicting;
    if (!mesh.eviction.compare_exchange_strong(state, Rescued, std::memory_order_acq_rel) &&
        state == Evicted &&
        mesh.eviction.compare_exchange_strong(state, Kept, std::memory_order_acq_rel)) {
        std::scoped_lock lock{g_mutex};
        g_pending.push_back(handle);
    }
    return nullptr;
}

void Prefetch(VAddr shape) {
    const u32 handle = Load<u32>(shape + ShapeHandle);
    if (handle < g_meshes.Size()) {
        const auto* const mesh = reinterpret_cast<const u8*>(&g_meshes[handle]);
        __builtin_prefetch(mesh);
        __builtin_prefetch(mesh + 64);
    }
}

void HoldRounded(bool hold) {
    g_rounded = hold;
}

u32 RoundedOffset(const Mesh& mesh) {
    return g_rounded && mesh.skin == 0 ? (mesh.vertex_bytes + 15) & ~15u : 0;
}

bool Start(const Device& device, Memory& memory) {
    g_device = &device;
    g_memory = &memory;
    memory.Refresh(0);
    // Areas that show their detailed models from further away hold more meshes at once.
    const u64 margin = std::max(Settings::Get().graphics.far_environment_detail, 100u);
    const u64 base =
        memory.DeviceBudget().budget <= SmallBudget ? SmallIndexCapacity : IndexCapacity;
    const u64 capacity = base + base * (margin - 100) / 300;
    g_index_buffer = CreateIndexBuffer(capacity);
    if (!g_index_buffer.buffer) {
        return false;
    }
    g_free_indices.emplace(0u, static_cast<u32>(capacity));
    g_stats.index_capacity = capacity;
    g_first_capacity = capacity;
    return true;
}

void DeviceGone() {
    for (u32 handle = 0; handle < g_resident.Size(); handle++) {
        g_resident[handle] = {};
    }
    g_staging.clear();
    g_evictions.clear();
    g_free_indices.clear();
    g_index_moving.clear();
    g_index_retiring.clear();
    g_stats = {};
    std::scoped_lock lock{g_mutex};
    for (const Retiring& r : g_retiring) {
        g_free.push_back(r.handle);
    }
    g_retiring.clear();
    // Every shape of the game is copied again from its data.
    g_pending.clear();
    for (u32 handle = 0; handle < g_unused; handle++) {
        Mesh& mesh = g_meshes[handle];
        mesh.ready.store(false, std::memory_order_relaxed);
        mesh.eviction.store(Kept, std::memory_order_relaxed);
        if (mesh.shape.load(std::memory_order_relaxed) != 0) {
            g_pending.push_back(handle);
        }
    }
}

// Moves meshes of the block the memory drains to its other blocks; a mesh that finds no room
// elsewhere ends the drain. A mesh being evicted or unloaded stays.
void Compact(vk::CommandBuffer cmd, u64 frame) {
    if (g_memory->Drains() != g_drains) {
        g_drains = g_memory->Drains();
        g_moving.clear();
        g_scanned = 0;
        g_scan_end = [] {
            std::scoped_lock lock{g_mutex};
            return g_unused;
        }();
    }
    for (const u32 end = std::min(g_scan_end, g_scanned + ScannedMeshes); g_scanned < end;
         g_scanned++) {
        const Buffer& vertices = g_resident[g_scanned].vertices;
        if (vertices.allocation != nullptr && g_memory->Drained(vertices.allocation)) {
            g_moving.push_back(g_scanned);
        }
    }
    u64 bytes = 0;
    while (!g_moving.empty() && bytes < MovedBytes) {
        const u32 handle = g_moving.back();
        g_moving.pop_back();
        Mesh& mesh = g_meshes[handle];
        Resident& resident = g_resident[handle];
        if (!mesh.ready.load(std::memory_order_acquire) ||
            mesh.eviction.load(std::memory_order_acquire) != Kept ||
            resident.vertices.allocation == nullptr ||
            !g_memory->Drained(resident.vertices.allocation)) {
            continue;
        }
        const Buffer moved =
            g_memory->CreateBuffer(resident.vertices.size, VertexUsage, Placement::Moved);
        if (!moved.buffer) {
            g_moving.clear();
            g_scanned = g_scan_end;
            break;
        }
        g_memory->Movable(moved.allocation);
        cmd.copyBuffer(resident.vertices.buffer, moved.buffer,
                       vk::BufferCopy{.size = resident.vertices.size}, g_device->dispatch);
        const auto rebase = [&](u64 address) {
            return address != 0 ? moved.address + (address - resident.vertices.address) : 0;
        };
        mesh.vertices = rebase(mesh.vertices);
        mesh.skin = rebase(mesh.skin);
        mesh.particles = rebase(mesh.particles);
        mesh.constraints = rebase(mesh.constraints);
        mesh.particle_map = rebase(mesh.particle_map);
        g_staging.push_back({.buffer = resident.vertices, .frame = frame + MovedFrames});
        resident.vertices = moved;
        bytes += moved.size;
    }
    if (bytes == 0) {
        return;
    }
    GlobalBarrier(
        *g_device, cmd, vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite,
        vk::PipelineStageFlagBits2::eVertexShader | vk::PipelineStageFlagBits2::eComputeShader |
            vk::PipelineStageFlagBits2::eCopy,
        vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eTransferRead);
}

// The copies into the shared index buffer, of this frame and the frames before, land before a
// copy reads or writes it.
void IndexCopiesLand(vk::CommandBuffer cmd) {
    GlobalBarrier(*g_device, cmd, vk::PipelineStageFlagBits2::eCopy,
                  vk::AccessFlagBits2::eTransferWrite, vk::PipelineStageFlagBits2::eCopy,
                  vk::AccessFlagBits2::eTransferRead | vk::AccessFlagBits2::eTransferWrite);
}

// A copy into the shared index buffer lands before later copies, draws and programs read it.
void IndexCopyLands(vk::CommandBuffer cmd) {
    GlobalBarrier(
        *g_device, cmd, vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite,
        vk::PipelineStageFlagBits2::eCopy | vk::PipelineStageFlagBits2::eIndexInput |
            vk::PipelineStageFlagBits2::eVertexShader | vk::PipelineStageFlagBits2::eComputeShader,
        vk::AccessFlagBits2::eTransferWrite | vk::AccessFlagBits2::eIndexRead |
            vk::AccessFlagBits2::eShaderStorageRead);
}

// Moves the indices of the meshes held above where the held indices would end packed into the
// lowest free ranges. Older frames draw from the old ranges for MovedFrames; then the shared index
// buffer shrinks to its highest held index plus slack.
void CompactIndices(vk::CommandBuffer cmd, u64 frame) {
    const auto& dl = g_device->dispatch;
    const u64 capacity = g_stats.index_capacity;
    const u64 packed = g_stats.indices_held + IndexSlack;
    if (packed + IndexShrink > capacity) {
        g_index_moving.clear();
        return;
    }
    if (g_index_moving.empty() && g_index_retiring.empty() && frame % ScanFrames == 0) {
        const u32 high = [] {
            std::scoped_lock lock{g_mutex};
            return g_unused;
        }();
        for (u32 handle = 0; handle < high; handle++) {
            const Resident& resident = g_resident[handle];
            if (resident.vertices.allocation != nullptr && resident.indices != 0 &&
                resident.first_index + resident.indices > packed) {
                g_index_moving.push_back(handle);
            }
        }
        std::ranges::sort(g_index_moving, {},
                          [](u32 handle) { return g_resident[handle].first_index; });
    }
    u64 bytes = 0;
    while (!g_index_moving.empty() && bytes < MovedBytes) {
        const u32 handle = g_index_moving.back();
        g_index_moving.pop_back();
        Mesh& mesh = g_meshes[handle];
        Resident& resident = g_resident[handle];
        if (!mesh.ready.load(std::memory_order_acquire) ||
            mesh.eviction.load(std::memory_order_acquire) != Kept ||
            resident.vertices.allocation == nullptr || resident.indices == 0) {
            continue;
        }
        u32 first = 0;
        if (!AllocateIndices(resident.indices, first)) {
            g_index_moving.clear();
            break;
        }
        if (first >= resident.first_index) {
            FreeIndices(first, resident.indices);
            g_index_moving.clear();
            break;
        }
        if (bytes == 0) {
            IndexCopiesLand(cmd);
        }
        cmd.copyBuffer(g_index_buffer.buffer, g_index_buffer.buffer,
                       vk::BufferCopy{.srcOffset = 2ull * resident.first_index,
                                      .dstOffset = 2ull * first,
                                      .size = 2ull * resident.indices},
                       dl);
        g_index_retiring.push_back({resident.first_index, resident.indices, frame + MovedFrames});
        mesh.shadow_first_index = first + (mesh.shadow_first_index - mesh.first_index);
        mesh.first_index = first;
        resident.first_index = first;
        bytes += 2ull * resident.indices;
    }
    if (bytes != 0) {
        IndexCopyLands(cmd);
        return;
    }
    if (!g_index_moving.empty() || !g_index_retiring.empty() || g_free_indices.empty()) {
        return;
    }
    const auto last = std::prev(g_free_indices.end());
    if (last->first + last->second != capacity) {
        return;
    }
    const u32 end = last->first;
    const u64 shrunk = (u64{end} + IndexSlack + (1u << 20) - 1) & ~u64{(1u << 20) - 1};
    if (shrunk + IndexShrink > capacity || !g_memory->Reserve(2 * shrunk)) {
        return;
    }
    Buffer shrunk_buffer = CreateIndexBuffer(shrunk);
    if (!shrunk_buffer.buffer) {
        return;
    }
    IndexCopiesLand(cmd);
    cmd.copyBuffer(g_index_buffer.buffer, shrunk_buffer.buffer, vk::BufferCopy{.size = 2ull * end},
                   dl);
    IndexCopyLands(cmd);
    g_staging.push_back({.buffer = g_index_buffer, .frame = frame});
    g_index_buffer = shrunk_buffer;
    g_free_indices.erase(last);
    g_free_indices.emplace(end, static_cast<u32>(shrunk - end));
    g_stats.index_capacity = shrunk;
    LOG_INFO(Render_Vulkan, "GR2port: the shared index buffer shrank to {} million indices",
             shrunk >> 20);
}

void Update(vk::CommandBuffer cmd, u64 frame, u64 completed) {
    Retire(frame, completed);
    const u32 seconds = static_cast<u32>(
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - g_start)
            .count());
    g_seconds.store(seconds, std::memory_order_relaxed);
    if (frame % ScanFrames == 0 && Textures::Squeezed()) {
        EvictUnused(frame, seconds);
    }
    Compact(cmd, frame);
    if (Textures::Reduced()) {
        CompactIndices(cmd, frame);
    }

    std::vector<u32> uploaded;
    u64 budget = UploadBudget;
    {
        std::scoped_lock lock{g_mutex};
        while (!g_pending.empty() && budget != 0) {
            const u32 handle = g_pending.front();
            g_pending.pop_front();
            Mesh& mesh = g_meshes[handle];
            const VAddr shape = mesh.shape.load(std::memory_order_relaxed);
            // A handle freed and reused before its first upload is queued twice.
            if (shape == 0 || g_resident[handle].vertices.buffer) {
                continue;
            }
            Source source;
            u32 first_index = 0;
            if (!ReadShape(shape, source)) {
                g_stats.skipped++;
                continue;
            }
            // The far shadow cascade's copy follows the mesh's indices.
            ShadowCopy shadow =
                BuildShadowCopy(source, source.vertex_bytes / std::max(source.stride, 1u));
            const u32 shadow_bytes = static_cast<u32>(2 * shadow.indices.size());
            const u32 held_indices = source.index_bytes / 2 + shadow_bytes / 2;
            if (!AllocateIndices(held_indices, first_index) &&
                (!GrowIndices(cmd, frame, held_indices) ||
                 !AllocateIndices(held_indices, first_index))) {
                // Until device memory has room for a larger index buffer, uploads wait.
                g_pending.push_front(handle);
                break;
            }
            // The skin stream or the rounded positions, then the cloth data, follow the vertex data
            // in the mesh's buffer.
            const u32 vertex_count = source.vertex_bytes / std::max(source.stride, 1u);
            const bool cloth = source.particles != 0 && source.stride != 0;
            const bool valid_cloth = cloth && ValidSoftBody(source, vertex_count);
            g_stats.bad_cloth += cloth && !valid_cloth;
            const auto align = [](u32 offset) { return (offset + 15) & ~15u; };
            const u32 skin_offset = align(source.vertex_bytes);
            const bool rounded = g_rounded && source.skin == 0;
            const u32 rounded_bytes =
                static_cast<u32>(sizeof(Rounded)) + vertex_count * RoundedPositionBytes;
            const u32 skin_end = source.skin != 0 ? skin_offset + source.skin_bytes
                                 : rounded        ? skin_offset + rounded_bytes
                                                  : source.vertex_bytes;
            const u32 particles_offset = align(skin_end);
            const u32 constraints_offset = align(particles_offset + source.particle_bytes);
            const u32 map_offset = align(constraints_offset + source.constraint_bytes);
            // The shaders read the map as u32s.
            const u32 data_end =
                valid_cloth ? map_offset + ((source.map_bytes + 3) & ~3u) : skin_end;
            // Zeros for reads past the last vertex: 16 bytes at an element's offset (at most 255),
            // or world.vert's whole read of 32 from its start (Scene::WholeVertexStride).
            constexpr u32 ElementTail = 272;
            const u32 vertex_region = data_end + ElementTail;
            const u64 bytes = u64{vertex_region} + source.index_bytes + shadow_bytes;
            if (!g_memory->Reserve(vertex_region)) {
                FreeIndices(first_index, held_indices);
                g_pending.push_front(handle);
                break;
            }
            Staging staging{
                .buffer = g_memory->CreateBuffer(bytes, vk::BufferUsageFlagBits::eTransferSrc,
                                                 Placement::Staging),
                .frame = frame,
            };
            Buffer vertices = g_memory->CreateBuffer(vertex_region, VertexUsage, Placement::Device);
            if (staging.buffer.mapped == nullptr || !vertices.buffer) {
                FreeIndices(first_index, held_indices);
                g_memory->Destroy(staging.buffer);
                g_memory->Destroy(vertices);
                g_stats.skipped++;
                continue;
            }
            std::memcpy(staging.buffer.mapped, reinterpret_cast<const void*>(source.vertices),
                        source.vertex_bytes);
            std::memset(staging.buffer.mapped + data_end, 0, ElementTail);
            if (source.skin != 0) {
                std::memcpy(staging.buffer.mapped + skin_offset,
                            reinterpret_cast<const void*>(source.skin), source.skin_bytes);
            }
            if (valid_cloth) {
                std::memcpy(staging.buffer.mapped + particles_offset,
                            reinterpret_cast<const void*>(source.particles), source.particle_bytes);
                std::memcpy(staging.buffer.mapped + constraints_offset,
                            reinterpret_cast<const void*>(source.constraints),
                            source.constraint_bytes);
                std::memcpy(staging.buffer.mapped + map_offset,
                            reinterpret_cast<const void*>(source.particle_map), source.map_bytes);
            }
            // Every index must name a vertex inside the copied vertex data. The game's copy is
            // read, as the staging memory is write-combined.
            u32 max_index = 0;
            if (source.index_bytes != 0) {
                std::memcpy(staging.buffer.mapped + vertex_region,
                            reinterpret_cast<const void*>(source.indices), source.index_bytes);
                std::memcpy(staging.buffer.mapped + vertex_region + source.index_bytes,
                            shadow.indices.data(), shadow_bytes);
                const auto* index_data = reinterpret_cast<const u16*>(source.indices);
                max_index = *std::max_element(index_data, index_data + source.index_bytes / 2);
            }
            if (g_stats.uploads_logged < LoggedUploads) {
                g_stats.uploads_logged++;
                LOG_INFO(Render_Vulkan,
                         "GR2port: mesh {:#x}: {} vertices of {} bytes, position format {} at {}, "
                         "{} indices up to {}",
                         shape, vertex_count, source.stride, source.position >> 8,
                         source.position & 0xff, source.index_bytes / 2, max_index);
            }
            if (source.stride == 0 || max_index >= vertex_count ||
                (source.skin != 0 && max_index >= source.skin_bytes / SkinStride)) {
                FreeIndices(first_index, held_indices);
                g_memory->Destroy(staging.buffer);
                g_memory->Destroy(vertices);
                g_stats.skipped++;
                g_stats.bad_indices++;
                continue;
            }
            const vk::BufferCopy vertex_copy{.size = vertex_region};
            cmd.copyBuffer(staging.buffer.buffer, vertices.buffer, vertex_copy, g_device->dispatch);
            if (source.index_bytes != 0) {
                const vk::BufferCopy index_copy{
                    .srcOffset = vertex_region,
                    .dstOffset = 2ull * first_index,
                    .size = (source.index_bytes & ~1u) + shadow_bytes,
                };
                cmd.copyBuffer(staging.buffer.buffer, g_index_buffer.buffer, index_copy,
                               g_device->dispatch);
            }
            mesh.vertices = vertices.address;
            mesh.first_index = first_index;
            mesh.indices = source.index_bytes / 2;
            mesh.stride = source.stride;
            mesh.vertex_bytes = source.vertex_bytes;
            mesh.position = source.position;
            mesh.texcoord = source.texcoord;
            mesh.texcoord1 = source.texcoord1;
            mesh.normal = source.normal;
            mesh.tangent = source.tangent;
            mesh.vertex_color = source.vertex_color;
            SetBox(source, vertex_count, mesh);
            if (rounded) {
                WriteRounded(source, vertex_count, mesh, staging.buffer.mapped + skin_offset);
            }
            SetWeightSum(source, mesh);
            std::unique_ptr<ChunkBox[]> chunk_tree = BuildChunks(source, mesh, mesh.chunks);
            mesh.chunk_tree = chunk_tree.get();
            mesh.tree_starts_at_box =
                chunk_tree != nullptr &&
                std::memcmp(chunk_tree[0].low, mesh.box_low, sizeof(mesh.box_low)) == 0 &&
                std::memcmp(chunk_tree[0].high, mesh.box_high, sizeof(mesh.box_high)) == 0;
            mesh.shadow_first_index = first_index + source.index_bytes / 2;
            mesh.shadow_chunks = shadow.chunks.get();
            mesh.shadow_indices = shadow_bytes / 2;
            g_stats.shadow_indices += shadow_bytes / 2;
            g_stats.shadow_source_indices += shadow.chunks ? source.index_bytes / 2 : 0;
            mesh.skin = source.skin != 0 ? vertices.address + skin_offset : 0;
            mesh.skin_bytes = source.skin != 0 ? source.skin_bytes : 0;
            mesh.particles = valid_cloth ? vertices.address + particles_offset : 0;
            mesh.constraints = valid_cloth ? vertices.address + constraints_offset : 0;
            mesh.particle_map = valid_cloth ? vertices.address + map_offset : 0;
            mesh.particle_count = valid_cloth ? source.particle_count : 0;
            if (valid_cloth && g_stats.cloth < LoggedCloth) {
                LOG_INFO(Render_Vulkan,
                         "GR2port: cloth of mesh {:#x}: {} particles, {} constraints, {} map "
                         "entries for {} vertices",
                         shape, source.particle_count, source.constraint_bytes / 4,
                         source.map_bytes / 2, vertex_count);
            }
            g_stats.no_texcoord += source.texcoord == 0;
            g_stats.no_normal += source.normal == 0;
            g_stats.skinned += source.skin != 0;
            g_stats.cloth += valid_cloth;
            g_memory->Movable(vertices.allocation);
            g_resident[handle] = {
                .vertices = vertices,
                .first_index = first_index,
                .indices = held_indices,
                .skinned = source.skin != 0,
                .cloth = valid_cloth,
                .chunk_tree = std::move(chunk_tree),
                .shadow_chunks = std::move(shadow.chunks),
            };
            g_staging.push_back(staging);
            g_stats.meshes++;
            g_stats.uploaded_bytes += bytes;
            g_stats.resident_bytes += bytes;
            uploaded.push_back(handle);
            budget = bytes >= budget ? 0 : budget - bytes;
        }
        g_stats.pending = static_cast<u32>(g_pending.size());
        g_stats.missed_unloads = g_missed_unloads;
        g_stats.lost_handles = g_lost_handles;
    }
    if (uploaded.empty()) {
        return;
    }
    GlobalBarrier(
        *g_device, cmd, vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite,
        vk::PipelineStageFlagBits2::eVertexShader | vk::PipelineStageFlagBits2::eIndexInput |
            vk::PipelineStageFlagBits2::eComputeShader,
        vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eIndexRead);
    for (const u32 handle : uploaded) {
        g_meshes[handle].ready.store(true, std::memory_order_release);
    }
}

vk::Buffer IndexBuffer() {
    return g_index_buffer.buffer;
}

u64 IndexAddress() {
    return g_index_buffer.address;
}

Stats TakeStats() {
    Stats stats = g_stats;
    g_stats.uploaded_bytes = 0;
    g_stats.skipped = 0;
    g_stats.bad_indices = 0;
    g_stats.bad_cloth = 0;
    return stats;
}

} // namespace Gr2Port::Meshes
