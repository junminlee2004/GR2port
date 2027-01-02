// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include "common/logging/log.h"
#include "graphics/gr2port/frame_generation.h"
#include "graphics/gr2port/memory.h"
#include "graphics/gr2port/merged_draws.h"
#include "graphics/gr2port/pipeline.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/shaders/velocity_comp.h"
#include "graphics/gr2port/shaders/velocity_levels_comp.h"
#include "graphics/gr2port/shaders/velocity_marks_comp.h"
#include "graphics/gr2port/shaders/world_motion_frag.h"
#include "graphics/gr2port/shaders/world_motion_marks_frag.h"
#include "graphics/gr2port/shaders/world_motion_vert.h"
#include "graphics/gr2port/upscaler.h"
#include "graphics/gr2port/velocity.h"
#include "graphics/gr2port/world.h"

namespace Gr2Port::Velocity {

namespace {

// The screen motion: x and y, all that its readers take.
constexpr vk::Format Format = vk::Format::eR16G16Sfloat;
constexpr vk::Format MotionFormat = vk::Format::eR16G16Sfloat;
// The pixels each way a group of velocity.comp takes: two for each of its 16 threads.
constexpr u32 GroupPixels = 32;

// velocity.comp's push constants.
struct Push {
    std::array<float, 2> clip_scale;
    std::array<float, 2> clip_first;
    std::array<std::array<float, 4>, 3> previous_clip;
    std::array<s32, 2> size;
    std::array<float, 2> texel_size;
};

const Device* g_device = nullptr;
Memory* g_memory = nullptr;
vk::Sampler g_sampler;
vk::DescriptorSetLayout g_layout;
vk::DescriptorPool g_pool;
vk::DescriptorSet g_set;
Pipeline g_pipeline;
// The same program, which also writes the occlusion's depth levels.
Pipeline g_levels_pipeline;
// Its marks and blocks and the depth levels alone, where Motion Warp alone takes the frame's
// motion.
Pipeline g_marks_pipeline;
// The Moving list's motion: the scene's and the characters' depth, and the pipeline.
vk::DescriptorSetLayout g_moving_layout;
vk::DescriptorSet g_moving_set;
Pipeline g_moving;
Image g_image;
// The size of the scene's images.
vk::Extent2D g_extent;
// The upscaler's and frame generation's motion, at the scene's size with either and one pixel
// without.
Image g_motion;
bool g_upscaler_motion = false;
// The Character list's measured motion, and both halves of the clip history.
bool g_character_motion = false;
Image g_character_motion_image;
// With Motion Warp: the blocks where a character may show (CharacterBlocksView).
bool g_character_blocks = false;
Image g_character_blocks_image;
// With Motion Warp: the marks of the scene's motion (MotionMarksView).
bool g_motion_marks = false;
Image g_motion_marks_image;
Buffer g_clip_history;
// The vertices each half holds; the capture reads it on the game's draw thread.
std::atomic<u32> g_clip_room{Scene::ClipHistoryVertices};
// After a growth found no memory, the frame of the next try, a report later.
u64 g_clip_retry = 0;
constexpr u64 ClipRetryFrames = 600;
// Outgrown histories, and the frame after the last that reads each.
std::vector<std::pair<Buffer, u64>> g_old_clip_histories;
// x, y and w of a clip position, and the vertex's own motion in two halves (character.vert).
constexpr u64 ClipBytes = 4 * sizeof(float);

// Clears an image to zeros in the general layout, after the last frame's uses in stages and before
// this frame's access there.
void ClearImage(vk::CommandBuffer cmd, vk::Image image, vk::PipelineStageFlags2 stages,
                vk::AccessFlags2 access) {
    constexpr auto Clear = vk::PipelineStageFlagBits2::eClear;
    constexpr auto Write = vk::AccessFlagBits2::eTransferWrite;
    ImageBarrier(*g_device, cmd, image, vk::ImageLayout::eUndefined, vk::ImageLayout::eGeneral,
                 stages, vk::AccessFlagBits2::eNone, Clear, Write);
    cmd.clearColorImage(
        image, vk::ImageLayout::eGeneral, vk::ClearColorValue{.float32 = std::array<float, 4>{}},
        vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}, g_device->dispatch);
    ImageBarrier(*g_device, cmd, image, vk::ImageLayout::eGeneral, vk::ImageLayout::eGeneral, Clear,
                 Write, stages, access);
}

// A pixel (x, y) at depth d of a frame of extent lies at clip x and y, at the distance
// 1 / (z (1 - 2d) + w) from the eye, and in the view at the distance times (X x, Y y, -1), for the
// inverse projection (X, Y, z, w). Over that distance, all it is in the last frame's clip space is
// linear in x, y and d.
Push PushOf(const Scene::Light& light, vk::Extent2D extent) {
    const double width = extent.width;
    const double height = extent.height;
    const std::array<double, 2> scale{2.0 / width, -2.0 / height};
    const std::array<double, 2> first{1.0 / width - 1.0, 1.0 - 1.0 / height};
    const auto& inverse = light.inverse_projection;
    Push push{
        .clip_scale = {static_cast<float>(scale[0]), static_cast<float>(scale[1])},
        .clip_first = {static_cast<float>(first[0]), static_cast<float>(first[1])},
        .size = {static_cast<s32>(extent.width), static_cast<s32>(extent.height)},
        .texel_size = {1.0f / static_cast<float>(g_extent.width),
                       1.0f / static_cast<float>(g_extent.height)},
    };
    constexpr std::array<u32, 3> Rows{0, 1, 3};
    for (u32 i = 0; i < Rows.size(); i++) {
        const auto column = [&](u32 c) { return double{light.view_to_previous[4 * c + Rows[i]]}; };
        const double x = column(0) * inverse[0];
        const double y = column(1) * inverse[1];
        push.previous_clip[i] = {
            static_cast<float>(x * scale[0]),
            static_cast<float>(y * scale[1]),
            static_cast<float>(-2.0 * inverse[2] * column(3)),
            static_cast<float>(x * first[0] + y * first[1] - column(2) +
                               (double{inverse[2]} + inverse[3]) * column(3)),
        };
    }
    return push;
}

} // namespace

bool Start(const Device& device, Memory& memory) {
    g_device = &device;
    g_memory = &memory;
    g_sampler = CreateSampler(device, vk::Filter::eNearest);
    const std::array<vk::DescriptorSetLayoutBinding, 7> bindings{{
        {0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eCompute,
         &g_sampler},
        {1, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eCompute,
         &g_sampler},
        {2, vk::DescriptorType::eStorageImage, 1, vk::ShaderStageFlagBits::eCompute},
        {3, vk::DescriptorType::eStorageImage, 1, vk::ShaderStageFlagBits::eCompute},
        {4, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eCompute,
         &g_sampler},
        {5, vk::DescriptorType::eStorageImage, 1, vk::ShaderStageFlagBits::eCompute},
        {6, vk::DescriptorType::eStorageImage, 1, vk::ShaderStageFlagBits::eCompute},
    }};
    g_layout = CreateSetLayout(device, bindings);
    const std::array<vk::DescriptorSetLayoutBinding, 3> moving_bindings{{
        {0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment,
         &g_sampler},
        {1, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment,
         &g_sampler},
        {2, vk::DescriptorType::eStorageImage, 1, vk::ShaderStageFlagBits::eFragment},
    }};
    g_moving_layout = CreateSetLayout(device, moving_bindings);
    const std::array<vk::DescriptorPoolSize, 2> sizes{{
        {vk::DescriptorType::eCombinedImageSampler, 5},
        {vk::DescriptorType::eStorageImage, 5},
    }};
    g_pool = CreateSetPool(device, 2, sizes);
    if (!g_sampler || !g_layout || !g_moving_layout || !g_pool) {
        return false;
    }
    const std::array layouts{g_layout, g_moving_layout};
    const auto sets = AllocateSets(device, g_pool, layouts);
    if (sets.empty()) {
        return false;
    }
    g_set = sets[0];
    g_moving_set = sets[1];
    const std::array set_layouts{g_layout};
    g_upscaler_motion = Upscaler::Active() || FrameGeneration::Made();
    g_character_motion = g_upscaler_motion && device.vertex_stores;
    if (g_character_motion) {
        g_clip_history =
            memory.CreateBuffer(2 * u64{Scene::ClipHistoryVertices} * ClipBytes,
                                vk::BufferUsageFlagBits::eStorageBuffer, Placement::Device);
        if (!g_clip_history.buffer) {
            return false;
        }
    }
    g_character_blocks = g_character_motion && FrameGeneration::Warps();
    // The Moving list's draws mark their pixels from the pixel shader.
    g_motion_marks = FrameGeneration::Warps() && (device.fragment_stores || !g_character_motion);
    // Motion Warp reads the marks instead: only an upscaler or another frame generation needs the
    // motion's image filled.
    const bool motion_filled = g_upscaler_motion && (!g_motion_marks || Upscaler::Active());
    const std::array<vk::Bool32, 4> constants{motion_filled, g_character_motion, g_character_blocks,
                                              g_motion_marks};
    const std::array<vk::SpecializationMapEntry, 4> entries{{
        {.constantID = 0, .offset = 0, .size = sizeof(vk::Bool32)},
        {.constantID = 1, .offset = sizeof(vk::Bool32), .size = sizeof(vk::Bool32)},
        {.constantID = 2, .offset = 2 * sizeof(vk::Bool32), .size = sizeof(vk::Bool32)},
        {.constantID = 3, .offset = 3 * sizeof(vk::Bool32), .size = sizeof(vk::Bool32)},
    }};
    const vk::SpecializationInfo specialization{
        .mapEntryCount = static_cast<u32>(entries.size()),
        .pMapEntries = entries.data(),
        .dataSize = sizeof(constants),
        .pData = constants.data(),
    };
    g_pipeline =
        CreateComputePipeline(device, VELOCITY_COMP, sizeof(Push), set_layouts, &specialization);
    const std::array levels_layouts{g_layout, World::DepthLevelLayout()};
    g_levels_pipeline = CreateComputePipeline(device, VELOCITY_LEVELS_COMP, sizeof(Push),
                                              levels_layouts, &specialization);
    if (g_character_blocks && g_motion_marks && !motion_filled) {
        g_marks_pipeline =
            CreateComputePipeline(device, VELOCITY_MARKS_COMP, sizeof(Push), levels_layouts);
        if (!g_marks_pipeline.pipeline) {
            return false;
        }
    }
    if (g_character_motion) {
        const std::array moving_set_layouts{g_moving_layout};
        // With Motion Warp the draws mark the pixels they give their motion.
        const std::span<const u32> fragment = g_motion_marks
                                                  ? std::span<const u32>{WORLD_MOTION_MARKS_FRAG}
                                                  : std::span<const u32>{WORLD_MOTION_FRAG};
        g_moving = CreateGraphicsPipeline(device, {
                                                      .vertex = WORLD_MOTION_VERT,
                                                      .fragment = fragment,
                                                      .color = MotionFormat,
                                                      .push_constant_bytes = sizeof(u64),
                                                      .set_layouts = moving_set_layouts,
                                                  });
        if (!g_moving.pipeline) {
            return false;
        }
    }
    return g_pipeline.pipeline && g_levels_pipeline.pipeline;
}

void DeviceGone() {
    // Start makes it for some settings only, which may have changed.
    g_marks_pipeline = {};
    g_image = {};
    g_motion = {};
    g_character_motion_image = {};
    g_character_blocks_image = {};
    g_motion_marks_image = {};
    g_clip_history = {};
    g_clip_room.store(Scene::ClipHistoryVertices, std::memory_order_relaxed);
    g_clip_retry = 0;
    g_old_clip_histories.clear();
}

bool Resize(vk::Extent2D extent, vk::ImageView depth, vk::ImageView character_depth) {
    g_extent = extent;
    g_memory->Destroy(g_image);
    g_image =
        g_memory->CreateImage(Format, extent,
                              vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled |
                                  vk::ImageUsageFlagBits::eTransferDst,
                              vk::ImageAspectFlagBits::eColor);
    g_memory->Destroy(g_motion);
    // The Moving list's motion draws into it.
    const vk::ImageUsageFlags moving_usage =
        g_character_motion ? vk::ImageUsageFlagBits::eColorAttachment : vk::ImageUsageFlags{};
    g_motion =
        g_memory->CreateImage(MotionFormat, g_upscaler_motion ? extent : vk::Extent2D{1, 1},
                              vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled |
                                  vk::ImageUsageFlagBits::eTransferDst | moving_usage,
                              vk::ImageAspectFlagBits::eColor);
    g_memory->Destroy(g_character_motion_image);
    g_character_motion_image = g_memory->CreateImage(
        CharacterMotionFormat, g_character_motion ? extent : vk::Extent2D{1, 1},
        vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled,
        vk::ImageAspectFlagBits::eColor);
    g_memory->Destroy(g_character_blocks_image);
    g_character_blocks_image = g_memory->CreateImage(
        vk::Format::eR32Uint,
        g_character_blocks
            ? vk::Extent2D{(extent.width + CharacterBlockPixels - 1) / CharacterBlockPixels,
                           (extent.height + CharacterBlockPixels - 1) / CharacterBlockPixels}
            : vk::Extent2D{1, 1},
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst,
        vk::ImageAspectFlagBits::eColor);
    g_memory->Destroy(g_motion_marks_image);
    g_motion_marks_image = g_memory->CreateImage(
        vk::Format::eR32Uint,
        g_motion_marks ? vk::Extent2D{(extent.width + MotionMarkPixels - 1) / MotionMarkPixels,
                                      (extent.height + MotionMarkPixels - 1) / MotionMarkPixels}
                       : vk::Extent2D{1, 1},
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled |
            vk::ImageUsageFlagBits::eTransferDst,
        vk::ImageAspectFlagBits::eColor);
    if (!g_image.image || !g_motion.image || !g_character_motion_image.image ||
        !g_character_blocks_image.image || !g_motion_marks_image.image) {
        return false;
    }
    constexpr auto ReadOnly = vk::ImageLayout::eDepthStencilReadOnlyOptimal;
    const vk::DescriptorImageInfo depth_info{.imageView = depth, .imageLayout = ReadOnly};
    const vk::DescriptorImageInfo character_info{.imageView = character_depth,
                                                 .imageLayout = ReadOnly};
    const vk::DescriptorImageInfo output_info{.imageView = g_image.view,
                                              .imageLayout = vk::ImageLayout::eGeneral};
    const vk::DescriptorImageInfo motion_info{.imageView = g_motion.view,
                                              .imageLayout = vk::ImageLayout::eGeneral};
    const vk::DescriptorImageInfo character_motion_info{
        .imageView = g_character_motion_image.view,
        .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal};
    const vk::DescriptorImageInfo blocks_info{.imageView = g_character_blocks_image.view,
                                              .imageLayout = vk::ImageLayout::eGeneral};
    const vk::DescriptorImageInfo marks_info{.imageView = g_motion_marks_image.view,
                                             .imageLayout = vk::ImageLayout::eGeneral};
    constexpr auto Combined = vk::DescriptorType::eCombinedImageSampler;
    constexpr auto Storage = vk::DescriptorType::eStorageImage;
    const std::array writes{
        ImageWrite(g_set, 0, Combined, depth_info),
        ImageWrite(g_set, 1, Combined, character_info),
        ImageWrite(g_set, 2, Storage, output_info),
        ImageWrite(g_set, 3, Storage, motion_info),
        ImageWrite(g_set, 4, Combined, character_motion_info),
        ImageWrite(g_set, 5, Storage, blocks_info),
        ImageWrite(g_set, 6, Storage, marks_info),
    };
    g_device->device.updateDescriptorSets(writes, {}, g_device->dispatch);
    const std::array moving_writes{
        ImageWrite(g_moving_set, 0, Combined, depth_info),
        ImageWrite(g_moving_set, 1, Combined, character_info),
        ImageWrite(g_moving_set, 2, Storage, marks_info),
    };
    g_device->device.updateDescriptorSets(moving_writes, {}, g_device->dispatch);
    return true;
}

void Record(vk::CommandBuffer cmd, bool drawn, const Scene::Light& light, vk::Extent2D extent,
            vk::DescriptorSet levels, bool viewed) {
    const auto& dl = g_device->dispatch;
    constexpr auto Compute = vk::PipelineStageFlagBits2::eComputeShader;
    constexpr auto Read = vk::AccessFlagBits2::eShaderSampledRead;
    // The program and the Moving list mark the scene's motion in a cleared image, and name it
    // either way. A frame that is not drawn marks none.
    constexpr auto Marks = Compute | vk::PipelineStageFlagBits2::eFragmentShader;
    constexpr auto MarksAccess =
        Read | vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite;
    ClearImage(cmd, g_motion_marks_image.image, Marks, MarksAccess);
    if (!drawn) {
        for (const vk::Image image : {g_image.image, g_motion.image}) {
            ClearImage(cmd, image, Compute, Read);
        }
        return;
    }
    for (const vk::Image image : {g_image.image, g_motion.image}) {
        ImageBarrier(*g_device, cmd, image, vk::ImageLayout::eUndefined, vk::ImageLayout::eGeneral,
                     Compute, vk::AccessFlagBits2::eNone, Compute,
                     vk::AccessFlagBits2::eShaderStorageWrite);
    }
    // The program marks the blocks where a character shows in a cleared image, and names it either
    // way.
    ClearImage(cmd, g_character_blocks_image.image, Compute,
               vk::AccessFlagBits2::eShaderStorageWrite);
    // The program names the measured motion's image either way.
    if (!g_character_motion) {
        ImageBarrier(*g_device, cmd, g_character_motion_image.image, vk::ImageLayout::eUndefined,
                     vk::ImageLayout::eShaderReadOnlyOptimal, Compute, vk::AccessFlagBits2::eNone,
                     Compute, Read);
    }
    const bool marks_alone = levels && !viewed && g_marks_pipeline.pipeline;
    const Pipeline& pipeline = marks_alone ? g_marks_pipeline
                               : levels    ? g_levels_pipeline
                                           : g_pipeline;
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline.pipeline, dl);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, pipeline.layout, 0, g_set, {}, dl);
    if (levels) {
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, pipeline.layout, 1, levels, {}, dl);
    }
    const Push push = PushOf(light, extent);
    cmd.pushConstants(pipeline.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push), &push,
                      dl);
    cmd.dispatch((extent.width + GroupPixels - 1) / GroupPixels,
                 (extent.height + GroupPixels - 1) / GroupPixels, 1, dl);
    for (const vk::Image image : {g_image.image, g_motion.image}) {
        ImageBarrier(*g_device, cmd, image, vk::ImageLayout::eGeneral, vk::ImageLayout::eGeneral,
                     Compute, vk::AccessFlagBits2::eShaderStorageWrite, Compute, Read);
    }
    // Motion Warp's copy reads the blocks, and the bloom's bright pass.
    ImageBarrier(*g_device, cmd, g_character_blocks_image.image, vk::ImageLayout::eGeneral,
                 vk::ImageLayout::eGeneral, Compute, vk::AccessFlagBits2::eShaderStorageWrite,
                 Compute | vk::PipelineStageFlagBits2::eFragmentShader,
                 vk::AccessFlagBits2::eShaderStorageRead);
    ImageBarrier(*g_device, cmd, g_motion_marks_image.image, vk::ImageLayout::eGeneral,
                 vk::ImageLayout::eGeneral, Compute, vk::AccessFlagBits2::eShaderStorageWrite,
                 Marks, MarksAccess);
}

void RecordMovingDraws(vk::CommandBuffer cmd, const Scene::Header& header, u64 packet_address,
                       u32 slot, vk::Extent2D extent) {
    if (header.draw_commands[static_cast<u32>(Scene::DrawList::Moving)] == 0) {
        return;
    }
    const auto& dl = g_device->dispatch;
    constexpr auto Compute = vk::PipelineStageFlagBits2::eComputeShader;
    constexpr auto Output = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
    // Record's program wrote the motion everywhere, and the readers after it sample it.
    ImageBarrier(
        *g_device, cmd, g_motion.image, vk::ImageLayout::eGeneral, vk::ImageLayout::eGeneral,
        Compute, vk::AccessFlagBits2::eShaderStorageWrite, Output,
        vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite);
    const vk::RenderingAttachmentInfo motion{
        .imageView = g_motion.view,
        .imageLayout = vk::ImageLayout::eGeneral,
        .loadOp = vk::AttachmentLoadOp::eLoad,
        .storeOp = vk::AttachmentStoreOp::eStore,
    };
    cmd.beginRendering({.renderArea = {{0, 0}, extent},
                        .layerCount = 1,
                        .colorAttachmentCount = 1,
                        .pColorAttachments = &motion},
                       dl);
    // The scene's jittered viewport puts the pixels where its depth has them.
    cmd.setViewport(0, Upscaler::SceneViewport(extent), dl);
    cmd.setScissor(0, vk::Rect2D{{0, 0}, extent}, dl);
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, g_moving.pipeline, dl);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, g_moving.layout, 0, g_moving_set, {},
                           dl);
    const u64 draws = packet_address + Scene::DrawsOffset;
    cmd.pushConstants(g_moving.layout, vk::ShaderStageFlagBits::eAllGraphics, 0, sizeof(draws),
                      &draws, dl);
    MergedDraws::Draw(cmd, Scene::DrawList::Moving, slot);
    cmd.endRendering(dl);
    // Motion Warp reads the marks the draws left.
    ImageBarrier(*g_device, cmd, g_motion_marks_image.image, vk::ImageLayout::eGeneral,
                 vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eFragmentShader,
                 vk::AccessFlagBits2::eShaderStorageWrite, Compute,
                 vk::AccessFlagBits2::eShaderSampledRead);
    ImageBarrier(*g_device, cmd, g_motion.image, vk::ImageLayout::eGeneral,
                 vk::ImageLayout::eGeneral, Output, vk::AccessFlagBits2::eColorAttachmentWrite,
                 Compute | vk::PipelineStageFlagBits2::eFragmentShader,
                 vk::AccessFlagBits2::eShaderSampledRead | vk::AccessFlagBits2::eShaderStorageRead);
}

vk::ImageView View() {
    return g_image.view;
}

vk::Image MotionImage() {
    return g_motion.image;
}

vk::ImageView MotionView() {
    return g_motion.view;
}

bool CharacterMotion() {
    return g_character_motion;
}

vk::Image CharacterMotionImage() {
    return g_character_motion_image.image;
}

vk::ImageView CharacterMotionView() {
    return g_character_motion_image.view;
}

vk::ImageView CharacterBlocksView() {
    return g_character_blocks_image.view;
}

bool MotionMarked() {
    return g_motion_marks;
}

vk::ImageView MotionMarksView() {
    return g_motion_marks_image.view;
}

u64 ClipHistory(u64 frame) {
    return g_clip_history.address +
           (frame & 1) * u64{g_clip_room.load(std::memory_order_relaxed)} * ClipBytes;
}

u32 ClipRoom() {
    // Without the motion pass nothing reads the history, and every draw fits.
    return g_character_motion ? g_clip_room.load(std::memory_order_relaxed)
                              : std::numeric_limits<u32>::max();
}

bool GrowClipHistory(u32 vertices, u64 frame) {
    u32 room = g_clip_room.load(std::memory_order_relaxed);
    // Doubled until a quarter of it is spare, as the scene ring's room grows.
    const u64 wanted = u64{vertices} / 3 * 4 + vertices % 3 + 1;
    while (room < wanted && room < (1u << 31)) {
        room *= 2;
    }
    if (!g_character_motion || room == g_clip_room.load(std::memory_order_relaxed) ||
        frame < g_clip_retry) {
        return false;
    }
    Buffer grown = g_memory->CreateBuffer(
        2 * u64{room} * ClipBytes, vk::BufferUsageFlagBits::eStorageBuffer, Placement::Device);
    if (!grown.buffer) {
        g_memory->Destroy(grown);
        g_clip_retry = frame + ClipRetryFrames;
        return false;
    }
    g_old_clip_histories.emplace_back(g_clip_history, frame);
    g_clip_history = grown;
    g_clip_room.store(room, std::memory_order_relaxed);
    LOG_INFO(Render_Vulkan, "GR2port: the clip history grew to {} vertices a frame", room);
    return true;
}

void FreeClipHistories(u64 done) {
    std::erase_if(g_old_clip_histories, [done](std::pair<Buffer, u64>& old) {
        if (old.second > done + 1) {
            return false;
        }
        g_memory->Destroy(old.first);
        return true;
    });
}

} // namespace Gr2Port::Velocity
