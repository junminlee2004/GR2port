// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

#include "common/logging/log.h"
#include "graphics/gr2port/memory.h"
#include "graphics/gr2port/pipeline.h"
#include "graphics/gr2port/point_lights.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/shaders/light_grid_comp.h"
#include "graphics/gr2port/shaders/light_grid_speedups_comp.h"

namespace Gr2Port::PointLights {

namespace {

constexpr u32 Cells = Scene::LightGridColumns * Scene::LightGridRows * Scene::LightGridSlices;
// The game's light indices to a cell. The most a cell needs lists every light of the view and an
// end.
constexpr u32 FirstEntries = 48;
constexpr u32 MostEntries = Scene::MaxPointLights + 1;
// Render frames after the device had no memory for a larger grid before the next try.
constexpr u64 GrowRetryFrames = 600;
constexpr vk::BufferUsageFlags GridUsage = vk::BufferUsageFlagBits::eStorageBuffer |
                                           vk::BufferUsageFlagBits::eTransferDst |
                                           vk::BufferUsageFlagBits::eTransferSrc;

struct GridPush {
    u64 light;
    u64 lights;
    u64 grid;
};

// A grid the frames up to frame can still read.
struct Retired {
    Buffer buffer;
    u64 frame;
};

const Device* g_device = nullptr;
Memory* g_memory = nullptr;
Pipeline g_pipeline;
Buffer g_grid;
u32 g_entries = FirstEntries;
// Whether the grid's header and lists are set: until the first frame clears them, the memory is
// undefined.
bool g_grid_cleared = false;
// A word per frame in flight: the most lights a cell had no room for in the frame's grid.
Buffer g_wanted;
u32 g_frames_in_flight = 0;
std::vector<Retired> g_retired;
u64 g_grow_retry = 0;

u64 GridBytes(u32 entries) {
    return (u64{Scene::LightGridHeader} + u64{Cells} * entries) * sizeof(u32);
}

// A grid with room for wanted lights in a cell, twice the entries at least, from this frame on.
void Grow(u32 wanted, u64 frame) {
    const u32 entries = std::min(std::max(2 * g_entries, wanted + 1), MostEntries);
    Buffer grid = g_memory->CreateBuffer(GridBytes(entries), GridUsage, Placement::Device);
    if (!grid.buffer) {
        g_memory->Destroy(grid);
        g_grow_retry = frame + GrowRetryFrames;
        return;
    }
    g_retired.push_back({g_grid, frame});
    g_grid = grid;
    g_grid_cleared = false;
    LOG_INFO(Render_Vulkan,
             "GR2port: a cell of the point lights' grid wanted {} lights; the cells grew from {} "
             "to {} entries",
             wanted, g_entries, entries);
    g_entries = entries;
}

} // namespace

bool Start(const Device& device, Memory& memory, u32 frames_in_flight) {
    g_device = &device;
    g_memory = &memory;
    g_frames_in_flight = frames_in_flight;
    g_pipeline =
        CreateComputePipeline(device,
                              Settings::Speedups() ? std::span<const u32>{LIGHT_GRID_SPEEDUPS_COMP}
                                                   : std::span<const u32>{LIGHT_GRID_COMP},
                              sizeof(GridPush));
    g_grid = memory.CreateBuffer(GridBytes(g_entries), GridUsage, Placement::Device);
    g_wanted = memory.CreateBuffer(u64{frames_in_flight} * sizeof(u32),
                                   vk::BufferUsageFlagBits::eTransferDst, Placement::Readback);
    if (g_wanted.mapped != nullptr) {
        std::memset(g_wanted.mapped, 0, g_wanted.size);
    }
    return g_pipeline.pipeline && g_grid.buffer && g_wanted.mapped != nullptr;
}

void DeviceGone() {
    g_grid_cleared = false;
    g_retired.clear();
    g_grow_retry = 0;
}

void Record(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, u64 frame,
            u64 completed) {
    const auto& dl = g_device->dispatch;
    std::erase_if(g_retired, [completed](Retired& retired) {
        if (retired.frame > completed) {
            return false;
        }
        g_memory->Destroy(retired.buffer);
        return true;
    });
    // The frame that last used this word is done.
    u32& wanted = reinterpret_cast<u32*>(g_wanted.mapped)[frame % g_frames_in_flight];
    if (wanted >= g_entries && g_entries < MostEntries && frame >= g_grow_retry) {
        Grow(wanted, frame);
    }
    wanted = 0;
    // Every cell's list is empty (~0) until the first build, for the passes that read the grid
    // before it.
    if (!g_grid_cleared) {
        g_grid_cleared = true;
        const std::array<u32, Scene::LightGridHeader> grid_header{g_entries, 0, 0, 0};
        cmd.updateBuffer(g_grid.buffer, 0, sizeof(grid_header), grid_header.data(), dl);
        cmd.fillBuffer(g_grid.buffer, sizeof(grid_header), VK_WHOLE_SIZE, ~0u, dl);
        const vk::MemoryBarrier2 cleared{
            .srcStageMask = vk::PipelineStageFlagBits2::eAllTransfer,
            .srcAccessMask = vk::AccessFlagBits2::eTransferWrite,
            .dstStageMask = vk::PipelineStageFlagBits2::eFragmentShader |
                            vk::PipelineStageFlagBits2::eComputeShader |
                            vk::PipelineStageFlagBits2::eAllTransfer,
            .dstAccessMask = vk::AccessFlagBits2::eShaderStorageRead |
                             vk::AccessFlagBits2::eShaderStorageWrite |
                             vk::AccessFlagBits2::eTransferWrite,
        };
        cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &cleared}, dl);
    }
    if (header.point_lights == 0) {
        return;
    }
    const GridPush push{
        .light = address + Scene::LightOffset,
        .lights = address + Scene::PointLightsOffset,
        .grid = g_grid.address,
    };
    // The last frame's passes read the grid, and its copy read the count of lights without room,
    // which starts again at 0.
    const vk::MemoryBarrier2 before{
        .srcStageMask = vk::PipelineStageFlagBits2::eFragmentShader |
                        vk::PipelineStageFlagBits2::eComputeShader |
                        vk::PipelineStageFlagBits2::eAllTransfer,
        .srcAccessMask =
            vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eTransferRead,
        .dstStageMask = vk::PipelineStageFlagBits2::eAllTransfer,
        .dstAccessMask = vk::AccessFlagBits2::eTransferWrite,
    };
    cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &before}, dl);
    cmd.fillBuffer(g_grid.buffer, sizeof(u32), sizeof(u32), 0, dl);
    const vk::MemoryBarrier2 reset{
        .srcStageMask = vk::PipelineStageFlagBits2::eAllTransfer,
        .srcAccessMask = vk::AccessFlagBits2::eTransferWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .dstAccessMask =
            vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
    };
    cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &reset}, dl);
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_pipeline.pipeline, dl);
    cmd.pushConstants(g_pipeline.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push), &push,
                      dl);
    // The experimental speedups' program takes a thread per cell, 8 x 8 cells to a workgroup.
    if (Settings::Speedups()) {
        cmd.dispatch((Scene::LightGridColumns + 7) / 8, (Scene::LightGridRows + 7) / 8,
                     Scene::LightGridSlices, dl);
    } else {
        cmd.dispatch(Scene::LightGridColumns, Scene::LightGridRows, Scene::LightGridSlices, dl);
    }
    const vk::MemoryBarrier2 after{
        .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eFragmentShader |
                        vk::PipelineStageFlagBits2::eComputeShader |
                        vk::PipelineStageFlagBits2::eAllTransfer,
        .dstAccessMask =
            vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eTransferRead,
    };
    cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &after}, dl);
    const vk::BufferCopy copy{
        .srcOffset = sizeof(u32),
        .dstOffset = (frame % g_frames_in_flight) * sizeof(u32),
        .size = sizeof(u32),
    };
    cmd.copyBuffer(g_grid.buffer, g_wanted.buffer, copy, dl);
    const vk::MemoryBarrier2 to_host{
        .srcStageMask = vk::PipelineStageFlagBits2::eAllTransfer,
        .srcAccessMask = vk::AccessFlagBits2::eTransferWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eHost,
        .dstAccessMask = vk::AccessFlagBits2::eHostRead,
    };
    cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &to_host}, dl);
}

u64 GridAddress() {
    return g_grid.address;
}

} // namespace Gr2Port::PointLights
