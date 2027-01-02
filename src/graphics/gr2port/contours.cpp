// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

#include "common/logging/log.h"
#include "graphics/gr2port/contours.h"
#include "graphics/gr2port/memory.h"
#include "graphics/gr2port/meshes.h"
#include "graphics/gr2port/pipeline.h"
#include "graphics/gr2port/shaders/contour_carried_frag.h"
#include "graphics/gr2port/shaders/contour_edges_comp.h"
#include "graphics/gr2port/shaders/contour_frag.h"
#include "graphics/gr2port/shaders/contour_vert.h"
#include "graphics/gr2port/upscaler.h"

namespace Gr2Port::Contours {

namespace {

// The records, the meshes' indices and the ribbons; for contour_edges.comp, the records' draws, the
// records and the frame's triangles.
struct Push {
    u64 contours;
    u64 indices;
    u64 ribbons;
    u64 draws;
    u32 records;
    u32 triangles;
};

const Device* g_device = nullptr;
Pipeline g_edges;
Pipeline g_pipeline;
// As g_pipeline, its lines also marking Motion Warp's image; only where pixel shaders may write.
vk::DescriptorSetLayout g_carried_layout;
Pipeline g_carried_pipeline;
Memory* g_memory = nullptr;
Buffer g_ribbons;
Buffer g_draws;
// The triangles and outlines the buffers have room for, and the buffers larger ones replaced, with
// the frame that replaced them.
u32 g_triangle_room = 0;
u32 g_contour_room = 0;
std::vector<std::pair<Buffer, u64>> g_old;

// Lists the ribbons and counts them into the draws, which start from the packet's draws in
// buffer.
void ListRibbons(vk::CommandBuffer cmd, const Scene::Header& header, u64 address,
                 vk::Buffer buffer) {
    const auto& dl = g_device->dispatch;
    // The deformers wrote the vertices of deformed meshes, and the last frame drew the ribbons from
    // its draws.
    GlobalBarrier(
        *g_device, cmd,
        vk::PipelineStageFlagBits2::eComputeShader | vk::PipelineStageFlagBits2::eVertexShader |
            vk::PipelineStageFlagBits2::eDrawIndirect,
        vk::AccessFlagBits2::eShaderStorageWrite,
        vk::PipelineStageFlagBits2::eComputeShader | vk::PipelineStageFlagBits2::eCopy,
        vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite |
            vk::AccessFlagBits2::eTransferWrite);
    // The packet's draws give each record's first vertex and no vertices yet.
    const vk::BufferCopy draws{
        .srcOffset = Scene::ContourCommandsOffset(header.room),
        .size = u64{header.contours} * sizeof(Scene::VertexCommand),
    };
    cmd.copyBuffer(buffer, g_draws.buffer, draws, dl);
    GlobalBarrier(*g_device, cmd, vk::PipelineStageFlagBits2::eCopy,
                  vk::AccessFlagBits2::eTransferWrite, vk::PipelineStageFlagBits2::eComputeShader,
                  vk::AccessFlagBits2::eShaderStorageRead |
                      vk::AccessFlagBits2::eShaderStorageWrite);
    const Push push{
        .contours = address + Scene::ContoursOffset(header.room),
        .indices = Meshes::IndexAddress(),
        .ribbons = g_ribbons.address,
        .draws = g_draws.address,
        .records = header.contours,
        .triangles = header.contour_triangles,
    };
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_edges.pipeline, dl);
    cmd.pushConstants(g_edges.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push), &push,
                      dl);
    cmd.dispatch((header.contour_triangles + 63) / 64, 1, 1, dl);
    GlobalBarrier(
        *g_device, cmd, vk::PipelineStageFlagBits2::eComputeShader,
        vk::AccessFlagBits2::eShaderStorageWrite,
        vk::PipelineStageFlagBits2::eVertexShader | vk::PipelineStageFlagBits2::eDrawIndirect,
        vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eIndirectCommandRead);
}

} // namespace

bool Start(const Device& device, Memory& memory, vk::Format color_format, vk::Format depth_format) {
    g_device = &device;
    g_memory = &memory;
    const bool buffers = Hold(Scene::StartRoom, 0);
    g_edges = CreateComputePipeline(device, CONTOUR_EDGES_COMP, sizeof(Push));
    GraphicsPipelineInfo info{
        .vertex = CONTOUR_VERT,
        .fragment = CONTOUR_FRAG,
        .color = color_format,
        .depth = depth_format,
        .depth_test = true,
        .depth_write = false,
        .depth_compare = vk::CompareOp::eGreaterOrEqual,
        .alpha_blend = true,
        .clear_target_alpha = true,
        .push_constant_bytes = sizeof(Push),
    };
    g_pipeline = CreateGraphicsPipeline(device, info);
    g_carried_layout = nullptr;
    g_carried_pipeline = {};
    if (device.fragment_stores) {
        const vk::DescriptorSetLayoutBinding carried{
            .binding = 0,
            .descriptorType = vk::DescriptorType::eStorageImage,
            .descriptorCount = 1,
            .stageFlags = vk::ShaderStageFlagBits::eFragment,
        };
        g_carried_layout = CreatePushSetLayout(device, std::span{&carried, 1});
        const std::array layouts{g_carried_layout};
        info.fragment = CONTOUR_CARRIED_FRAG;
        info.set_layouts = layouts;
        g_carried_pipeline = CreateGraphicsPipeline(device, info);
    }
    return buffers && g_edges.pipeline && g_pipeline.pipeline;
}

void DeviceGone() {
    g_ribbons = {};
    g_draws = {};
    g_triangle_room = 0;
    g_contour_room = 0;
    g_old.clear();
}

void RecordEdges(vk::CommandBuffer cmd, const Scene::Header& header, u64 address,
                 vk::Buffer buffer) {
    if (header.contour_triangles == 0) {
        return;
    }
    ListRibbons(cmd, header, address, buffer);
}

void Record(vk::CommandBuffer cmd, const Scene::Header& header, u64 address, vk::Buffer buffer,
            vk::Extent2D extent, vk::ImageView carried) {
    if (!g_pipeline.pipeline || header.contour_triangles == 0) {
        return;
    }
    const auto& dl = g_device->dispatch;
    const Pipeline& pipeline =
        carried && g_carried_pipeline.pipeline ? g_carried_pipeline : g_pipeline;
    const vk::Viewport viewport = Upscaler::SceneViewport(extent);
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline.pipeline, dl);
    cmd.setViewport(0, viewport, dl);
    cmd.setScissor(0, vk::Rect2D{{0, 0}, extent}, dl);
    if (pipeline.pipeline == g_carried_pipeline.pipeline) {
        const vk::DescriptorImageInfo image{.imageView = carried,
                                            .imageLayout = vk::ImageLayout::eGeneral};
        const vk::WriteDescriptorSet write{
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = vk::DescriptorType::eStorageImage,
            .pImageInfo = &image,
        };
        cmd.pushDescriptorSetKHR(vk::PipelineBindPoint::eGraphics, pipeline.layout, 0, write, dl);
    }
    const Push push{
        .contours = address + Scene::ContoursOffset(header.room),
        .indices = Meshes::IndexAddress(),
        .ribbons = g_ribbons.address,
    };
    cmd.pushConstants(pipeline.layout, vk::ShaderStageFlagBits::eAllGraphics, 0, sizeof(push),
                      &push, dl);
    cmd.drawIndirect(g_draws.buffer, 0, header.contours, sizeof(Scene::VertexCommand), dl);
}

bool Hold(const Scene::Room& room, u64 frame) {
    const u32 triangles = std::max(room.contour_triangles, g_triangle_room);
    const u32 contours = std::max(room.contours, g_contour_room);
    if (triangles == g_triangle_room && contours == g_contour_room) {
        return true;
    }
    // Room for a ribbon on each edge of the frame's triangles.
    Buffer ribbons =
        g_memory->CreateBuffer(u64{triangles} * 3 * sizeof(u32),
                               vk::BufferUsageFlagBits::eStorageBuffer, Placement::Device);
    Buffer draws = g_memory->CreateBuffer(u64{contours} * sizeof(Scene::VertexCommand),
                                          vk::BufferUsageFlagBits::eStorageBuffer |
                                              vk::BufferUsageFlagBits::eIndirectBuffer |
                                              vk::BufferUsageFlagBits::eTransferDst,
                                          Placement::Device);
    if (!ribbons.buffer || !draws.buffer) {
        g_memory->Destroy(ribbons);
        g_memory->Destroy(draws);
        return false;
    }
    for (Buffer* held : {&g_ribbons, &g_draws}) {
        if (held->buffer) {
            g_old.emplace_back(*held, frame);
        }
    }
    g_ribbons = ribbons;
    g_draws = draws;
    if (g_triangle_room != 0) {
        LOG_INFO(Render_Vulkan, "GR2port: the outlines' buffers grew to {} triangles, {} outlines",
                 triangles, contours);
    }
    g_triangle_room = triangles;
    g_contour_room = contours;
    return true;
}

void Free(u64 done) {
    std::erase_if(g_old, [done](std::pair<Buffer, u64>& old) {
        if (old.second > done + 1) {
            return false;
        }
        g_memory->Destroy(old.first);
        return true;
    });
}

} // namespace Gr2Port::Contours
