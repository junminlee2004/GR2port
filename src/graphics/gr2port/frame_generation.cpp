// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include "common/logging/log.h"
#include "common/thread.h"
#include "graphics/gr2_fsr3/vk_trampolines.h"
#include "graphics/gr2port/device_lost.h"
#include "graphics/gr2port/frame_generation.h"
#include "graphics/gr2port/look.h"
#include "graphics/gr2port/low_latency.h"
#include "graphics/gr2port/memory.h"
#include "graphics/gr2port/pipeline.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/shaders/frame_generation_behind_comp.h"
#include "graphics/gr2port/shaders/frame_generation_depth_comp.h"
#include "graphics/gr2port/shaders/frame_generation_glow_comp.h"
#include "graphics/gr2port/shaders/frame_generation_near_comp.h"
#include "graphics/gr2port/shaders/frame_generation_tiles_comp.h"
#include "graphics/gr2port/shaders/frame_generation_warp_comp.h"
#include "graphics/gr2port/swapchain.h"
#include "graphics/gr2port/textures.h"
#include "graphics/gr2port/ui.h"
#include "graphics/gr2port/upscaler.h"
#include "graphics/gr2port/vblank.h"
#include "graphics/gr2port/velocity.h"

// <vulkan/vulkan.h> must first be included through vk_common.h, which configures it.
#include <ffx_vk_fsr3_3_1_5_bridge.h>
#include <ffx_vk_portable.h>

namespace Gr2Port::FrameGeneration {

namespace {

using Clock = std::chrono::steady_clock;

constexpr vk::Format DepthFormat = vk::Format::eD32Sfloat;
constexpr vk::Format MotionFormat = vk::Format::eR16G16Sfloat;
// FSR 3.1.6's depth, which grows away from the camera.
constexpr vk::Format Fsr316DepthFormat = vk::Format::eR32Sfloat;
// Motion Warp's nearest surfaces and the nearest surface of each tile of them: motion and depth.
constexpr vk::Format TilesFormat = vk::Format::eR16G16B16A16Sfloat;
constexpr u32 TileTexels = 8;
// Each of Motion Warp's nearest surfaces takes a block of the scene's pixels, as many along a side
// as fit a scene this wide into this many texels.
constexpr u32 NearWidth = 960;
// The characters' outlines reach about 2.5 pixels past them in a scene 1920 pixels wide.
constexpr u32 OutlineReach = 3;
constexpr u32 OutlineReachWidth = 1920;
constexpr u32 MaxReach = 6;
constexpr u32 GroupPixels = 8;
// The longest wait between a frame's two presents: half a frame at 20 fps.
constexpr Clock::duration MaxHalfFrame = std::chrono::milliseconds{25};
// The subgroup operations of the frame interpolation's and the optical flow's shaders.
constexpr vk::SubgroupFeatureFlags SubgroupOperations = vk::SubgroupFeatureFlagBits::eBasic |
                                                        vk::SubgroupFeatureFlagBits::eArithmetic |
                                                        vk::SubgroupFeatureFlagBits::eQuad;

const Device* g_device = nullptr;
Memory* g_memory = nullptr;
// Frame generation is chosen and the GPU runs it.
bool g_runs = false;
// FSR 3.1.6's frame generation runs where the device takes derivatives in compute shaders and its
// context is made, else FSR 3.1.4's.
bool g_fsr316 = false;
FfxVkFsr3_3_1_6FrameGenerationContext* g_context_316 = nullptr;
// FSR 3.1.6 keeps a frame's image views until the GPU is done with it: the frame ids it keeps,
// each with the renderer frame that recorded it.
std::deque<std::pair<u64, u64>> g_kept;
// The pass that writes FSR 3.1.6's depth from the scene's.
vk::Sampler g_sampler;
vk::DescriptorSetLayout g_layout;
vk::DescriptorPool g_pool;
vk::DescriptorSet g_set;
Pipeline g_depth_pass;
Image g_depth;
FfxVkPortableFrameGenerationContext* g_context = nullptr;
// Motion Warp runs in place of FSR 3.1: from each of the game's frames, the frame half a frame
// after it, which the window shows half a frame after it. Its passes: the nearest surfaces of
// blocks of the scene, the nearest of each tile of them, and the warp, which reads the frame's
// picture through a set of its own.
bool g_warp = false;
vk::Sampler g_nearest;
vk::Sampler g_linear;
vk::DescriptorSetLayout g_near_layout;
vk::DescriptorSetLayout g_tiles_layout;
vk::DescriptorSetLayout g_warp_layout;
vk::DescriptorSetLayout g_shown_layout;
vk::DescriptorSetLayout g_behind_layout;
vk::DescriptorPool g_warp_pool;
vk::DescriptorSet g_near_set;
vk::DescriptorSet g_tiles_set;
vk::DescriptorSet g_warp_set;
Pipeline g_near_pass;
Pipeline g_tiles_pass;
Pipeline g_glow_pass;
Pipeline g_behind_pass;
Pipeline g_warp_pass;
Image g_near;
Image g_tiles;
// The farthest surface of each tile.
Image g_backs;
// For each texel of the near image, how much of the bloom there is the Character list's
// (frame_generation_warp.comp's GLOW).
Image g_glow;
// The scene's pixels along a side of the block each nearest surface takes, and the pixels around
// the block it looks for the nearest surface in.
std::array<u32, 2> g_near_constants{};
// The sprites that move with their emitter, at the scene's size, in the general layout: their
// motion in x and y, and their reversed depth, 0 where none is (Particles::RecordSpriteMotion), and
// whether this frame's sprites were drawn into them.
Image g_sprites;
Image g_sprite_depths;
bool g_sprites_drawn = false;
// The world behind the Character list, at the scene's size: the scene's colour before the list
// draws, with the sky (CopyBehind), whether this frame copied it, and the address of the frame's
// grade, which tones it as the picture.
Image g_behind;
bool g_behind_copied = false;
u64 g_grade_address = 0;
// The darkest and the brightest colours of the picture the grade's Composite makes, a step of 8
// bits wider (SetPictureRange).
std::array<float, 4> g_picture_lowest{};
std::array<float, 4> g_picture_highest{1.0f, 1.0f, 1.0f, 1.0f};
// Motion Warp's characters: the set of their pass's inputs, their depth in the generated frame,
// whether they drew into this frame's, and the views of the scene's and the characters' depth.
vk::DescriptorSetLayout g_character_layout;
Image g_drawn;
bool g_characters = false;
vk::ImageView g_scene_depth;
vk::ImageView g_character_depth;
// What FSR 3.1.4's context was made with, which each frame is checked against.
FfxVkPortableFrameGenerationCreateInfo g_create{};
vk::Extent2D g_render;
// The size of the frame's world, which Dynamic Resolution draws into the top left of the scene's
// images.
vk::Extent2D g_frame;
vk::Extent2D g_picture;
// The back buffer without the HUD.
Image g_hudless;
// What frame generation reads for a frame whose back buffer holds no world of its own: no motion,
// and a depth at the far plane, as the version reads depth.
Image g_still_motion;
Image g_still_depth;
bool g_still_cleared = false;
// The generated picture.
Image g_output;
u32 g_frame_rate = 30;
u64 g_frame_id = 0;
// The next frame starts the history again.
bool g_reset = true;
// This frame's picture without the HUD was copied.
bool g_copied = false;
// Whether the last frame took a generated present, as the log last said.
std::optional<bool> g_logged_presents;
u64 g_logged_issues = 0;
bool g_failed_logged = false;
// The game's frame time, from the generated presents, which the render thread reads.
std::atomic<Clock::rep> g_interval{};
Clock::time_point g_last_present{};
// Render thread: the frame's presents are timed (Swapchain::Timed); the time from its first present
// to its second, and the share of the frame's motion Motion Warp goes on by.
bool g_timed = false;
Clock::duration g_offset{};
float g_share = 0.5f;
// The frame's SetCameraSteadiness.
float g_camera_steadiness = 1.0f;
// Motion Warp's push constants: the share, whether the characters drew into the frame, the sizes
// of the frame's nearest surfaces and of the frame, whether the frame copied the world behind the
// Character list, and the addresses of the frame's grade and of the meter's state.
struct WarpPush {
    float share;
    u32 characters;
    std::array<s32, 2> near_frame;
    std::array<s32, 2> frame;
    u32 behind;
    u32 padding;
    u64 grade;
    u64 meter;
    std::array<float, 4> picture_lowest;
    std::array<float, 4> picture_highest;
};
// The nearest surfaces' push constants: g_near_constants, the frame's size and whether the
// characters' motion is measured.
struct NearPush {
    std::array<u32, 2> constants;
    std::array<s32, 2> frame;
    u32 measured;
};
// The world behind the Character list's push constants: the frame's size and the blocks around a
// block where a character may show that are copied (frame_generation_behind.comp).
struct BehindPush {
    std::array<s32, 2> frame;
    s32 reach;
};
// The warp reads the world behind the Character list within BehindReach of the frame's width from
// a place where it or an enemy shows (frame_generation_warp.comp's BehindColour): the hidden
// ground within OutlineClear of one, and the references 3.5 OutlineClear on from the list's edge
// it finds, which the edge's 6 halvings leave at most 2 / 64 of the frame from the hidden ground,
// as the frame's edges let a place go on by at most a frame. BehindPixels more take its filter.
constexpr float BehindReach = 4.5f * 5.0f / 1920.0f + 2.0f / 64.0f;
constexpr float BehindPixels = 2.0f;

Clock::duration Interval() {
    return Clock::duration{g_interval.load(std::memory_order_relaxed)};
}

// Takes presented, the time of a frame's first present, into the game's frame time. A sample counts
// at most twice or half the frame time so far, which a pause or a hitch then moves only a little.
void ObserveFrame(Clock::time_point presented) {
    if (g_last_present != Clock::time_point{}) {
        const Clock::duration frame =
            std::chrono::duration_cast<Clock::duration>(std::chrono::seconds{1}) / g_frame_rate;
        const Clock::duration interval = Interval();
        const Clock::duration sample =
            std::clamp(presented - g_last_present, interval / 2, interval * 2);
        g_interval.store(std::max(interval + (sample - interval) / 8, frame).count(),
                         std::memory_order_relaxed);
    }
    g_last_present = presented;
}

// Render thread, for the frame being recorded: half the game's frame time between its presents
// and half its motion for Motion Warp; timed, the whole refreshes nearest half the frame time and
// the share of the frame time they are, so that the generated frame shows where things are when
// it shows.
void PlanPresents() {
    const Clock::duration interval = Interval();
    g_offset = interval / 2;
    g_share = 0.5f;
    const double rate = Vblank::RefreshRate();
    if (!g_timed || rate <= 0.0 || interval <= Clock::duration::zero()) {
        return;
    }
    const auto refresh =
        std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>{1.0 / rate});
    const Clock::rep refreshes = std::max<Clock::rep>((g_offset + refresh / 2) / refresh, 1);
    g_offset = refresh * refreshes;
    g_share =
        std::min(static_cast<float>(g_offset.count()) / static_cast<float>(interval.count()), 1.0f);
}

FfxVkPortableImage PortableImage(vk::Image image, vk::Format format, vk::Extent2D extent,
                                 vk::ImageUsageFlags usage, vk::ImageAspectFlags aspect,
                                 FfxVkPortableResourceState state) {
    return {
        .structSize = sizeof(FfxVkPortableImage),
        .image = static_cast<VkImage>(image),
        .format = static_cast<VkFormat>(format),
        .extent = {extent.width, extent.height},
        .mipCount = 1,
        .arrayLayers = 1,
        .usage = static_cast<VkImageUsageFlags>(usage),
        .aspect = static_cast<VkImageAspectFlags>(aspect),
        .state = state,
    };
}

// With the GPU idle: frees the context and the images.
void Free() {
    if (g_context_316 != nullptr) {
        ffxVkFsr3_3_1_6FrameGenerationContextDestroy(g_context_316);
        g_context_316 = nullptr;
    }
    g_kept.clear();
    if (g_context != nullptr) {
        ffxVkPortableFrameGenerationContextDestroy(g_context);
        g_context = nullptr;
    }
    g_memory->Destroy(g_depth);
    g_memory->Destroy(g_near);
    g_memory->Destroy(g_sprites);
    g_memory->Destroy(g_sprite_depths);
    g_memory->Destroy(g_behind);
    g_memory->Destroy(g_tiles);
    g_memory->Destroy(g_backs);
    g_memory->Destroy(g_glow);
    g_memory->Destroy(g_drawn);
    g_memory->Destroy(g_hudless);
    g_memory->Destroy(g_output);
    g_memory->Destroy(g_still_motion);
    g_memory->Destroy(g_still_depth);
}

// Makes FSR 3.1.6's context and its depth for a scene of render and a picture of picture.
bool MakeFsr316(vk::Extent2D render, vk::Extent2D picture) {
    const FfxVkFsr3_3_1_6FrameGenerationCreateInfo info{
        .physicalDevice = static_cast<VkPhysicalDevice>(g_device->gpu),
        .device = static_cast<VkDevice>(g_device->device),
        .maxRenderWidth = render.width,
        .maxRenderHeight = render.height,
        .displayWidth = picture.width,
        .displayHeight = picture.height,
        .colorFormat = static_cast<VkFormat>(Ui::TargetFormat),
    };
    if (const FfxVkFsr3_3_1_6FrameGenerationResult result =
            ffxVkFsr3_3_1_6FrameGenerationContextCreate(&info, &g_context_316);
        result != FFX_VK_FSR3_3_1_6_FRAMEGEN_OK) {
        LOG_WARNING(Render_Vulkan,
                    "GR2port frame generation: the FSR 3.1.6 context was not made ({}); FSR "
                    "3.1.4 runs",
                    static_cast<s32>(result));
        return false;
    }
    g_depth =
        g_memory->CreateImage(Fsr316DepthFormat, render,
                              vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled,
                              vk::ImageAspectFlagBits::eColor);
    return true;
}

// Makes FSR 3.1.4's context for a scene of render and a picture of picture.
bool MakeFsr314(vk::Extent2D render, vk::Extent2D picture) {
    const FfxVkPortableDeviceInfo device_info{
        .structSize = sizeof(FfxVkPortableDeviceInfo),
        .instance = static_cast<VkInstance>(g_device->instance),
        .physicalDevice = static_cast<VkPhysicalDevice>(g_device->gpu),
        .device = static_cast<VkDevice>(g_device->device),
        .getDeviceProcAddr = Gr2Fsr3::DeviceProcAddr(),
        .queue = static_cast<VkQueue>(g_device->queue),
        .queueFamilyIndex = g_device->queue_family,
        // Upscaler::ExtendDevice enables it with frame generation; every Vulkan 1.3 GPU has it.
        .subgroupSizeControlEnabled = VK_TRUE,
        .synchronization2Enabled = VK_TRUE,
        .shaderStorageImageWriteWithoutFormatEnabled = VK_TRUE,
    };
    // The scene's depth is reversed: cleared to 0, nearer is greater. The back buffer holds the
    // sRGB of the picture.
    g_create = {
        .structSize = sizeof(FfxVkPortableFrameGenerationCreateInfo),
        .flags = FFX_VK_PORTABLE_CONTEXT_DEPTH_INVERTED,
        .maxRenderSize = {render.width, render.height},
        .displaySize = {picture.width, picture.height},
        .interpolationSourceFormat = static_cast<VkFormat>(Ui::TargetFormat),
        .outputFormat = static_cast<VkFormat>(Ui::TargetFormat),
    };
    const FfxVkPortableResult result =
        ffxVkPortableFrameGenerationContextCreate(&device_info, &g_create, &g_context);
    if (result != FFX_VK_PORTABLE_OK) {
        g_context = nullptr;
        LOG_ERROR(Render_Vulkan,
                  "GR2port frame generation: the FSR 3.1.4 context was not made ({})",
                  static_cast<s32>(result));
        return false;
    }
    return true;
}

// With the GPU idle: makes a context and the images for a scene of render and a picture of
// picture. Every pipeline is made with the context.
bool Make(vk::Extent2D render, vk::Extent2D picture) {
    Free();
    const auto start = Clock::now();
    if (g_warp) {
        constexpr auto Usage = vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled;
        const u32 block = std::max((render.width + NearWidth - 1) / NearWidth, 1u);
        g_near_constants = {
            block,
            std::clamp((OutlineReach * render.width + OutlineReachWidth / 2) / OutlineReachWidth,
                       1u, MaxReach)};
        const vk::Extent2D near{(render.width + block - 1) / block,
                                (render.height + block - 1) / block};
        // The pixels a group of 8 by 8 texels gathers from each way (frame_generation_near.comp),
        // in its shared memory if they fit.
        const u32 gathered = (block + 2 * g_near_constants[1] + 1) & ~1u;
        const u32 spread = (7 * block + gathered + 1) & ~1u;
        const u32 shared_bytes =
            g_device->gpu.getProperties(g_device->dispatch).limits.maxComputeSharedMemorySize;
        const u32 spread_constant = spread * spread * sizeof(float) <= shared_bytes ? spread : 2;
        const vk::SpecializationMapEntry spread_entry{.constantID = 0, .size = sizeof(u32)};
        const vk::SpecializationInfo spread_info{
            .mapEntryCount = 1,
            .pMapEntries = &spread_entry,
            .dataSize = sizeof(spread_constant),
            .pData = &spread_constant,
        };
        DestroyPipeline(*g_device, g_near_pass);
        g_near_pass = CreateComputePipeline(*g_device, FRAME_GENERATION_NEAR_COMP, sizeof(NearPush),
                                            std::array{g_near_layout}, &spread_info);
        if (!g_near_pass.pipeline) {
            return false;
        }
        const vk::Extent2D tiles{(near.width + TileTexels - 1) / TileTexels,
                                 (near.height + TileTexels - 1) / TileTexels};
        g_near = g_memory->CreateImage(TilesFormat, near, Usage, vk::ImageAspectFlagBits::eColor);
        constexpr auto SpriteUsage = vk::ImageUsageFlagBits::eColorAttachment |
                                     vk::ImageUsageFlagBits::eSampled |
                                     vk::ImageUsageFlagBits::eTransferDst;
        g_sprites = g_memory->CreateImage(SpriteMotionFormat, render, SpriteUsage,
                                          vk::ImageAspectFlagBits::eColor);
        g_sprite_depths = g_memory->CreateImage(SpriteDepthFormat, render, SpriteUsage,
                                                vk::ImageAspectFlagBits::eColor);
        g_behind = g_memory->CreateImage(Look::SceneFormat, render,
                                         vk::ImageUsageFlagBits::eSampled |
                                             vk::ImageUsageFlagBits::eStorage,
                                         vk::ImageAspectFlagBits::eColor);
        g_tiles = g_memory->CreateImage(TilesFormat, tiles, Usage, vk::ImageAspectFlagBits::eColor);
        g_backs = g_memory->CreateImage(TilesFormat, tiles, Usage, vk::ImageAspectFlagBits::eColor);
        g_glow = g_memory->CreateImage(TilesFormat, near, Usage, vk::ImageAspectFlagBits::eColor);
        g_drawn = g_memory->CreateImage(CharacterDepthFormat, picture,
                                        vk::ImageUsageFlagBits::eDepthStencilAttachment |
                                            vk::ImageUsageFlagBits::eSampled,
                                        vk::ImageAspectFlagBits::eDepth);
    } else {
        if (g_fsr316 && !MakeFsr316(render, picture)) {
            g_fsr316 = false;
        }
        if (!g_fsr316 && !MakeFsr314(render, picture)) {
            return false;
        }
    }
    g_hudless = g_memory->CreateImage(
        Ui::TargetFormat, picture,
        vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled |
            vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst,
        vk::ImageAspectFlagBits::eColor);
    // Motion Warp's characters draw into it.
    g_output = g_memory->CreateImage(
        Ui::TargetFormat, picture,
        vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eStorage |
            (g_warp ? vk::ImageUsageFlagBits::eColorAttachment : vk::ImageUsageFlags{}),
        vk::ImageAspectFlagBits::eColor);
    // Motion Warp moves the world alone, and reads no still motion and depth.
    constexpr vk::ImageUsageFlags StillUsage = vk::ImageUsageFlagBits::eSampled |
                                               vk::ImageUsageFlagBits::eStorage |
                                               vk::ImageUsageFlagBits::eTransferDst;
    if (!g_warp) {
        g_still_motion = g_memory->CreateImage(MotionFormat, render, StillUsage,
                                               vk::ImageAspectFlagBits::eColor);
        g_still_depth = g_fsr316 ? g_memory->CreateImage(Fsr316DepthFormat, render, StillUsage,
                                                         vk::ImageAspectFlagBits::eColor)
                                 : g_memory->CreateImage(DepthFormat, render,
                                                         vk::ImageUsageFlagBits::eSampled |
                                                             vk::ImageUsageFlagBits::eTransferDst,
                                                         vk::ImageAspectFlagBits::eDepth);
    }
    if (!g_hudless.image || !g_output.image || (g_fsr316 && !g_depth.image) ||
        (g_warp ? !g_near.image || !g_sprites.image || !g_sprite_depths.image || !g_behind.image ||
                      !g_tiles.image || !g_backs.image || !g_glow.image || !g_drawn.image
                : !g_still_motion.image || !g_still_depth.image)) {
        LOG_ERROR(Render_Vulkan, "GR2port frame generation: no images for a {}x{} picture",
                  picture.width, picture.height);
        Free();
        return false;
    }
    g_render = render;
    g_frame = render;
    g_picture = picture;
    g_reset = true;
    g_copied = false;
    g_still_cleared = false;
    g_logged_issues = 0;
    g_failed_logged = false;
    LOG_INFO(Render_Vulkan, "GR2port frame generation: {} {}x{} -> {}x{}, made in {} ms",
             g_warp     ? "Motion Warp"
             : g_fsr316 ? "FSR 3.1.6"
                        : "FSR 3.1.4",
             render.width, render.height, picture.width, picture.height,
             std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
    return true;
}

void LogFailureOnce(const char* what, s32 result) {
    if (!g_failed_logged) {
        g_failed_logged = true;
        LOG_ERROR(Render_Vulkan, "GR2port frame generation: {} failed ({})", what, result);
    }
}

// Makes the pass that writes FSR 3.1.6's depth from the scene's.
bool MakeDepthPass(const Device& device) {
    const auto& dl = device.dispatch;
    const vk::SamplerCreateInfo sampler_info{
        .magFilter = vk::Filter::eNearest,
        .minFilter = vk::Filter::eNearest,
        .mipmapMode = vk::SamplerMipmapMode::eNearest,
        .addressModeU = vk::SamplerAddressMode::eClampToEdge,
        .addressModeV = vk::SamplerAddressMode::eClampToEdge,
        .addressModeW = vk::SamplerAddressMode::eClampToEdge,
    };
    g_sampler = device.device.createSampler(sampler_info, nullptr, dl).value;
    const std::array<vk::DescriptorSetLayoutBinding, 2> bindings{{
        {0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eCompute,
         &g_sampler},
        {1, vk::DescriptorType::eStorageImage, 1, vk::ShaderStageFlagBits::eCompute},
    }};
    g_layout = CreateSetLayout(device, bindings);
    const std::array<vk::DescriptorPoolSize, 2> sizes{{
        {vk::DescriptorType::eCombinedImageSampler, 1},
        {vk::DescriptorType::eStorageImage, 1},
    }};
    g_pool = device.device
                 .createDescriptorPool({.maxSets = 1,
                                        .poolSizeCount = static_cast<u32>(sizes.size()),
                                        .pPoolSizes = sizes.data()},
                                       nullptr, dl)
                 .value;
    if (!g_sampler || !g_layout || !g_pool) {
        return false;
    }
    const auto [result, sets] = device.device.allocateDescriptorSets(
        {.descriptorPool = g_pool, .descriptorSetCount = 1, .pSetLayouts = &g_layout}, dl);
    if (result != vk::Result::eSuccess) {
        return false;
    }
    g_set = sets[0];
    const std::array set_layouts{g_layout};
    g_depth_pass = CreateComputePipeline(device, FRAME_GENERATION_DEPTH_COMP, 0, set_layouts);
    return static_cast<bool>(g_depth_pass.pipeline);
}

// Makes Motion Warp's passes: the scene's depth and motion, the nearest surfaces and the frame's
// picture read texel by texel, and the picture without the HUD filtered.
bool MakeWarpPasses(const Device& device) {
    const auto& dl = device.dispatch;
    vk::SamplerCreateInfo sampler_info{
        .magFilter = vk::Filter::eNearest,
        .minFilter = vk::Filter::eNearest,
        .mipmapMode = vk::SamplerMipmapMode::eNearest,
        .addressModeU = vk::SamplerAddressMode::eClampToEdge,
        .addressModeV = vk::SamplerAddressMode::eClampToEdge,
        .addressModeW = vk::SamplerAddressMode::eClampToEdge,
    };
    g_nearest = device.device.createSampler(sampler_info, nullptr, dl).value;
    sampler_info.magFilter = vk::Filter::eLinear;
    sampler_info.minFilter = vk::Filter::eLinear;
    g_linear = device.device.createSampler(sampler_info, nullptr, dl).value;
    constexpr auto Compute = vk::ShaderStageFlagBits::eCompute;
    constexpr auto Sampled = vk::DescriptorType::eCombinedImageSampler;
    constexpr auto Storage = vk::DescriptorType::eStorageImage;
    const std::array<vk::DescriptorSetLayoutBinding, 7> near_bindings{{
        {0, Sampled, 1, Compute, &g_nearest},
        {1, Sampled, 1, Compute, &g_nearest},
        {2, Storage, 1, Compute},
        {3, Sampled, 1, Compute, &g_nearest},
        {4, Sampled, 1, Compute, &g_nearest},
        {5, Sampled, 1, Compute, &g_nearest},
        {6, Sampled, 1, Compute, &g_nearest},
    }};
    const std::array<vk::DescriptorSetLayoutBinding, 3> tiles_bindings{{
        {0, Sampled, 1, Compute, &g_nearest},
        {1, Storage, 1, Compute},
        {2, Storage, 1, Compute},
    }};
    const std::array<vk::DescriptorSetLayoutBinding, 12> warp_bindings{{
        {0, Sampled, 1, Compute, &g_linear},
        {1, Sampled, 1, Compute, &g_nearest},
        {2, Sampled, 1, Compute, &g_nearest},
        {3, Storage, 1, Compute},
        {4, Sampled, 1, Compute, &g_nearest},
        {5, Sampled, 1, Compute, &g_nearest},
        {6, Sampled, 1, Compute, &g_nearest},
        {7, Sampled, 1, Compute, &g_nearest},
        {8, Sampled, 1, Compute, &g_nearest},
        {9, Sampled, 1, Compute, &g_linear},
        {10, Storage, 1, Compute},
        {11, Sampled, 1, Compute, &g_linear},
    }};
    const std::array<vk::DescriptorSetLayoutBinding, 2> shown_bindings{{
        {0, Sampled, 1, Compute, &g_nearest},
        {1, Sampled, 1, Compute, &g_linear},
    }};
    const std::array<vk::DescriptorSetLayoutBinding, 3> behind_bindings{{
        {0, Sampled, 1, Compute, &g_nearest},
        {1, Storage, 1, Compute},
        {2, Storage, 1, Compute},
    }};
    constexpr auto Fragment = vk::ShaderStageFlagBits::eFragment;
    const std::array<vk::DescriptorSetLayoutBinding, 2> character_bindings{{
        {0, Sampled, 1, Fragment, &g_linear},
        {1, Sampled, 1, Fragment, &g_nearest},
    }};
    g_near_layout = CreateSetLayout(device, near_bindings);
    g_tiles_layout = CreateSetLayout(device, tiles_bindings);
    g_warp_layout = CreateSetLayout(device, warp_bindings);
    // The frame's picture and the bloom its tonemap added are pushed with each frame.
    g_shown_layout = device.device
                         .createDescriptorSetLayout(
                             {.flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
                              .bindingCount = static_cast<u32>(shown_bindings.size()),
                              .pBindings = shown_bindings.data()},
                             nullptr, dl)
                         .value;
    // The scene's colour the copy reads is pushed with each frame.
    g_behind_layout = device.device
                          .createDescriptorSetLayout(
                              {.flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
                               .bindingCount = static_cast<u32>(behind_bindings.size()),
                               .pBindings = behind_bindings.data()},
                              nullptr, dl)
                          .value;
    g_character_layout =
        device.device
            .createDescriptorSetLayout(
                {.flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
                 .bindingCount = static_cast<u32>(character_bindings.size()),
                 .pBindings = character_bindings.data()},
                nullptr, dl)
            .value;
    const std::array<vk::DescriptorPoolSize, 2> sizes{{
        {Sampled, 17},
        {Storage, 5},
    }};
    g_warp_pool = device.device
                      .createDescriptorPool({.maxSets = 3,
                                             .poolSizeCount = static_cast<u32>(sizes.size()),
                                             .pPoolSizes = sizes.data()},
                                            nullptr, dl)
                      .value;
    if (!g_nearest || !g_linear || !g_near_layout || !g_tiles_layout || !g_warp_layout ||
        !g_shown_layout || !g_character_layout || !g_warp_pool) {
        return false;
    }
    const std::array layouts{g_near_layout, g_tiles_layout, g_warp_layout};
    const auto [result, sets] = device.device.allocateDescriptorSets(
        {.descriptorPool = g_warp_pool,
         .descriptorSetCount = static_cast<u32>(layouts.size()),
         .pSetLayouts = layouts.data()},
        dl);
    if (result != vk::Result::eSuccess) {
        return false;
    }
    g_near_set = sets[0];
    g_tiles_set = sets[1];
    g_warp_set = sets[2];
    g_tiles_pass = CreateComputePipeline(device, FRAME_GENERATION_TILES_COMP,
                                         sizeof(std::array<s32, 2>), std::array{g_tiles_layout});
    g_glow_pass = CreateComputePipeline(device, FRAME_GENERATION_GLOW_COMP, sizeof(WarpPush),
                                        std::array{g_warp_layout, g_shown_layout});
    g_warp_pass = CreateComputePipeline(device, FRAME_GENERATION_WARP_COMP, sizeof(WarpPush),
                                        std::array{g_warp_layout, g_shown_layout});
    g_behind_pass = CreateComputePipeline(device, FRAME_GENERATION_BEHIND_COMP, sizeof(BehindPush),
                                          std::array{g_behind_layout});
    return g_tiles_pass.pipeline && g_glow_pass.pipeline && g_warp_pass.pipeline &&
           g_behind_pass.pipeline;
}

// Points Motion Warp's passes at the scene's depth through depth, the characters' through
// character_depth, the scene's and the characters' motion and the images Make made.
void WriteWarpSets(vk::ImageView depth, vk::ImageView character_depth) {
    constexpr auto General = vk::ImageLayout::eGeneral;
    constexpr auto ReadOnly = vk::ImageLayout::eShaderReadOnlyOptimal;
    const vk::DescriptorImageInfo depth_info{.imageView = depth, .imageLayout = ReadOnly};
    const vk::DescriptorImageInfo motion_info{.imageView = Velocity::MotionView(),
                                              .imageLayout = General};
    const vk::DescriptorImageInfo near_written{.imageView = g_near.view, .imageLayout = General};
    const vk::DescriptorImageInfo sprites_info{.imageView = g_sprites.view, .imageLayout = General};
    const vk::DescriptorImageInfo sprite_depths_info{.imageView = g_sprite_depths.view,
                                                     .imageLayout = General};
    const vk::DescriptorImageInfo tiles_written{.imageView = g_tiles.view, .imageLayout = General};
    const vk::DescriptorImageInfo backs_written{.imageView = g_backs.view, .imageLayout = General};
    const vk::DescriptorImageInfo drawn_info{.imageView = g_drawn.view, .imageLayout = ReadOnly};
    const vk::DescriptorImageInfo character_depth_info{
        .imageView = character_depth, .imageLayout = vk::ImageLayout::eDepthStencilReadOnlyOptimal};
    // Without its motion measured the Character list draws into no frame of Motion Warp's, which
    // reads the scene's motion in its place.
    const bool measured = Velocity::CharacterMotion();
    const vk::DescriptorImageInfo character_motion_info{
        .imageView = measured ? Velocity::CharacterMotionView() : Velocity::MotionView(),
        .imageLayout = measured ? ReadOnly : General};
    const vk::DescriptorImageInfo picture_info{.imageView = g_hudless.view,
                                               .imageLayout = ReadOnly};
    const vk::DescriptorImageInfo output_info{.imageView = g_output.view, .imageLayout = General};
    const vk::DescriptorImageInfo behind_info{.imageView = g_behind.view, .imageLayout = ReadOnly};
    const vk::DescriptorImageInfo glow_info{.imageView = g_glow.view, .imageLayout = General};
    const auto write = [](vk::DescriptorSet set, u32 binding, const vk::DescriptorImageInfo& info,
                          vk::DescriptorType type) {
        return vk::WriteDescriptorSet{
            .dstSet = set,
            .dstBinding = binding,
            .descriptorCount = 1,
            .descriptorType = type,
            .pImageInfo = &info,
        };
    };
    constexpr auto Sampled = vk::DescriptorType::eCombinedImageSampler;
    constexpr auto Storage = vk::DescriptorType::eStorageImage;
    const std::array writes{
        write(g_near_set, 0, depth_info, Sampled),
        write(g_near_set, 1, motion_info, Sampled),
        write(g_near_set, 2, near_written, Storage),
        write(g_near_set, 3, sprites_info, Sampled),
        write(g_near_set, 4, character_depth_info, Sampled),
        write(g_near_set, 5, character_motion_info, Sampled),
        write(g_near_set, 6, sprite_depths_info, Sampled),
        write(g_tiles_set, 0, near_written, Sampled),
        write(g_tiles_set, 1, tiles_written, Storage),
        write(g_tiles_set, 2, backs_written, Storage),
        write(g_warp_set, 0, picture_info, Sampled),
        write(g_warp_set, 1, near_written, Sampled),
        write(g_warp_set, 2, tiles_written, Sampled),
        write(g_warp_set, 3, output_info, Storage),
        write(g_warp_set, 4, backs_written, Sampled),
        write(g_warp_set, 5, drawn_info, Sampled),
        write(g_warp_set, 6, depth_info, Sampled),
        write(g_warp_set, 7, character_depth_info, Sampled),
        write(g_warp_set, 8, character_motion_info, Sampled),
        write(g_warp_set, 9, behind_info, Sampled),
        write(g_warp_set, 10, glow_info, Storage),
        write(g_warp_set, 11, glow_info, Sampled),
    };
    g_device->device.updateDescriptorSets(writes, {}, g_device->dispatch);
}

// Outside rendering: clears the still motion and depth.
void ClearStill(vk::CommandBuffer cmd) {
    const auto& dl = g_device->dispatch;
    constexpr auto Clear = vk::PipelineStageFlagBits2::eClear;
    constexpr auto Compute = vk::PipelineStageFlagBits2::eComputeShader;
    constexpr auto Write = vk::AccessFlagBits2::eTransferWrite;
    constexpr auto TransferDst = vk::ImageLayout::eTransferDstOptimal;
    constexpr vk::ImageSubresourceRange ColorRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    ImageBarrier(*g_device, cmd, g_still_motion.image, vk::ImageLayout::eUndefined,
                 vk::ImageLayout::eGeneral, Compute, vk::AccessFlagBits2::eNone, Clear, Write);
    cmd.clearColorImage(g_still_motion.image, vk::ImageLayout::eGeneral,
                        vk::ClearColorValue{std::array{0.0f, 0.0f, 0.0f, 0.0f}}, ColorRange, dl);
    ImageBarrier(*g_device, cmd, g_still_motion.image, vk::ImageLayout::eGeneral,
                 vk::ImageLayout::eGeneral, Clear, Write, Compute,
                 vk::AccessFlagBits2::eShaderSampledRead | vk::AccessFlagBits2::eShaderStorageRead);
    // FSR 3.1.6's depth is 1 at the far plane, the scene's reversed depth 0.
    const vk::ImageAspectFlags aspect =
        g_fsr316 ? vk::ImageAspectFlagBits::eColor : vk::ImageAspectFlagBits::eDepth;
    ImageBarrier(*g_device, cmd, g_still_depth.image, vk::ImageLayout::eUndefined, TransferDst,
                 Compute, vk::AccessFlagBits2::eNone, Clear, Write, aspect);
    if (g_fsr316) {
        cmd.clearColorImage(g_still_depth.image, TransferDst,
                            vk::ClearColorValue{std::array{1.0f, 1.0f, 1.0f, 1.0f}}, ColorRange,
                            dl);
    } else {
        cmd.clearDepthStencilImage(g_still_depth.image, TransferDst,
                                   vk::ClearDepthStencilValue{0.0f, 0},
                                   vk::ImageSubresourceRange{aspect, 0, 1, 0, 1}, dl);
    }
    ImageBarrier(*g_device, cmd, g_still_depth.image, TransferDst,
                 vk::ImageLayout::eShaderReadOnlyOptimal, Clear, Write, Compute,
                 vk::AccessFlagBits2::eShaderSampledRead, aspect);
}

// FSR 3.1.6's frame generation from motion and picture, and from the depth its pass first writes
// from the scene's. If world is false, from the still depth instead.
bool RecordFsr316(vk::CommandBuffer cmd, vk::Image motion, vk::Image picture,
                  const Upscaler::View& view, Upscaler::Offset jitter, bool reset, bool world) {
    const auto& dl = g_device->dispatch;
    constexpr auto Compute = vk::PipelineStageFlagBits2::eComputeShader;
    constexpr auto General = vk::ImageLayout::eGeneral;
    constexpr auto ReadOnly = vk::ImageLayout::eShaderReadOnlyOptimal;
    constexpr auto Sampled = vk::ImageUsageFlagBits::eSampled;
    constexpr auto Storage = vk::ImageUsageFlagBits::eStorage;
    constexpr vk::ImageUsageFlags Transfer =
        vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst;
    // The frame's world in the top left of the images, or the still images whole.
    const vk::Extent2D size = world ? g_frame : g_render;
    if (world) {
        // The last frame's interpolation read the depth.
        ImageBarrier(*g_device, cmd, g_depth.image, vk::ImageLayout::eUndefined, General, Compute,
                     vk::AccessFlagBits2::eNone, Compute, vk::AccessFlagBits2::eShaderStorageWrite);
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_depth_pass.pipeline, dl);
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, g_depth_pass.layout, 0, g_set, {},
                               dl);
        cmd.dispatch((g_frame.width + GroupPixels - 1) / GroupPixels,
                     (g_frame.height + GroupPixels - 1) / GroupPixels, 1, dl);
        ImageBarrier(*g_device, cmd, g_depth.image, General, ReadOnly, Compute,
                     vk::AccessFlagBits2::eShaderStorageWrite, Compute,
                     vk::AccessFlagBits2::eShaderSampledRead);
    }
    const auto image = [](vk::Image image, vk::Format format, vk::Extent2D extent,
                          vk::ImageLayout layout, vk::ImageUsageFlags usage) {
        return FfxVkFsr3_3_1_6FrameGenerationImage{
            .image = static_cast<VkImage>(image),
            .format = static_cast<VkFormat>(format),
            .width = extent.width,
            .height = extent.height,
            .layout = static_cast<VkImageLayout>(layout),
            .usage = static_cast<VkImageUsageFlags>(usage),
        };
    };
    const FfxVkFsr3_3_1_6FrameGenerationImage color =
        image(picture, Ui::TargetFormat, g_picture, ReadOnly,
              vk::ImageUsageFlagBits::eColorAttachment | Sampled | Transfer);
    const FfxVkFsr3_3_1_6FrameGenerationPrepareInfo prepare{
        .commandBuffer = static_cast<VkCommandBuffer>(cmd),
        .color = color,
        .hudlessColor =
            image(g_hudless.image, Ui::TargetFormat, g_picture, ReadOnly, Sampled | Transfer),
        .depth = image(world ? g_depth.image : g_still_depth.image, Fsr316DepthFormat, g_render,
                       ReadOnly, Sampled | Storage),
        .motionVectors = image(motion, MotionFormat, g_render, General, Sampled | Storage),
        .renderWidth = size.width,
        .renderHeight = size.height,
        .jitterOffsetX = jitter.x,
        .jitterOffsetY = jitter.y,
        // The velocity is clip-space motion: half the size in pixels per unit, y up.
        .motionVectorScaleX = 0.5f * static_cast<float>(size.width),
        .motionVectorScaleY = -0.5f * static_cast<float>(size.height),
        .frameTimeMilliseconds = view.frame_ms,
        .minLuminance = 0.0f,
        .maxLuminance = 1.0f,
        .transferFunction = FFX_VK_FSR3_3_1_6_FRAMEGEN_TRANSFER_SRGB,
        .cameraNear = view.near_plane,
        .cameraFar = view.far_plane,
        .viewSpaceToMeters = 1.0f,
        .cameraVerticalFovRadians = view.fov,
        // Frame interpolation 3.1.6 does not read the camera's place and axes.
        .frameId = g_frame_id,
        .reset = reset ? VK_TRUE : VK_FALSE,
    };
    // Without a distortion field, over the whole picture.
    const FfxVkFsr3_3_1_6FrameGenerationDispatchInfo dispatch{
        .commandBuffer = static_cast<VkCommandBuffer>(cmd),
        .color = color,
        .output = image(g_output.image, Ui::TargetFormat, g_picture, General, Sampled | Storage),
        .displayWidth = g_picture.width,
        .displayHeight = g_picture.height,
        .frameTimeMilliseconds = view.frame_ms,
        .cameraNear = view.near_plane,
        .cameraFar = view.far_plane,
        .viewSpaceToMeters = 1.0f,
        .cameraVerticalFovRadians = view.fov,
        .minLuminance = 0.0f,
        .maxLuminance = 1.0f,
        .transferFunction = FFX_VK_FSR3_3_1_6_FRAMEGEN_TRANSFER_SRGB,
        .frameId = g_frame_id,
        .reset = reset ? VK_TRUE : VK_FALSE,
    };
    bool made = false;
    if (const FfxVkFsr3_3_1_6FrameGenerationResult prepared =
            ffxVkFsr3_3_1_6FrameGenerationContextRecordPrepare(g_context_316, &prepare);
        prepared != FFX_VK_FSR3_3_1_6_FRAMEGEN_OK) {
        LogFailureOnce("the prepare", static_cast<s32>(prepared));
    } else if (const FfxVkFsr3_3_1_6FrameGenerationResult dispatched =
                   ffxVkFsr3_3_1_6FrameGenerationContextRecordDispatch(g_context_316, &dispatch);
               dispatched != FFX_VK_FSR3_3_1_6_FRAMEGEN_OK) {
        LogFailureOnce("the dispatch", static_cast<s32>(dispatched));
    } else {
        made = true;
    }
    return made;
}

// FSR 3.1.4's frame generation from depth, motion and picture, of a world of size in their top
// left.
bool RecordFsr314(vk::CommandBuffer cmd, vk::Image depth, vk::Image motion, vk::Image picture,
                  const Upscaler::View& view, Upscaler::Offset jitter, bool reset,
                  vk::Extent2D size) {
    constexpr auto Depth = vk::ImageAspectFlagBits::eDepth;
    constexpr auto Color = vk::ImageAspectFlagBits::eColor;
    constexpr auto Sampled = vk::ImageUsageFlagBits::eSampled;
    const FfxVkPortableImage hudless = PortableImage(
        g_hudless.image, Ui::TargetFormat, g_picture,
        Sampled | vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst,
        Color, FFX_VK_PORTABLE_RESOURCE_STATE_COMPUTE_READ);
    const FfxVkPortableFrameGenerationPrepareInfo prepare{
        .structSize = sizeof(FfxVkPortableFrameGenerationPrepareInfo),
        .commandBuffer = static_cast<VkCommandBuffer>(cmd),
        .depth = PortableImage(depth, DepthFormat, g_render, Sampled, Depth,
                               FFX_VK_PORTABLE_RESOURCE_STATE_COMPUTE_READ),
        .motionVectors = PortableImage(motion, MotionFormat, g_render,
                                       Sampled | vk::ImageUsageFlagBits::eStorage, Color,
                                       FFX_VK_PORTABLE_RESOURCE_STATE_GENERIC_READ),
        .renderSize = {size.width, size.height},
        .jitterOffset = {jitter.x, jitter.y},
        // The velocity is clip-space motion: half the size in pixels per unit, y up.
        .motionVectorScale = {0.5f * static_cast<float>(size.width),
                              -0.5f * static_cast<float>(size.height)},
        .frameTimeMilliseconds = view.frame_ms,
        .cameraNear = view.near_plane,
        .cameraFar = view.far_plane,
        .cameraVerticalFovRadians = view.fov,
        .viewSpaceToMeters = 1.0f,
        .minLuminance = 0.0f,
        .maxLuminance = 1.0f,
        .transferFunction = FFX_VK_PORTABLE_TRANSFER_FUNCTION_SRGB,
        .reset = reset ? VK_TRUE : VK_FALSE,
        .frameId = g_frame_id,
    };
    const FfxVkPortableFrameGenerationDispatchInfo dispatch{
        .structSize = sizeof(FfxVkPortableFrameGenerationDispatchInfo),
        .commandBuffer = static_cast<VkCommandBuffer>(cmd),
        .currentColor = PortableImage(picture, Ui::TargetFormat, g_picture,
                                      vk::ImageUsageFlagBits::eColorAttachment | Sampled |
                                          vk::ImageUsageFlagBits::eTransferSrc |
                                          vk::ImageUsageFlagBits::eTransferDst,
                                      Color, FFX_VK_PORTABLE_RESOURCE_STATE_COMPUTE_READ),
        .hudlessColor = hudless,
        // Absent images still carry their size.
        .distortionField = {.structSize = sizeof(FfxVkPortableImage)},
        .output = PortableImage(g_output.image, Ui::TargetFormat, g_picture,
                                Sampled | vk::ImageUsageFlagBits::eStorage, Color,
                                FFX_VK_PORTABLE_RESOURCE_STATE_UNORDERED_ACCESS),
        .displaySize = {g_picture.width, g_picture.height},
        .interpolationRect = {0, 0, g_picture.width, g_picture.height},
        .frameTimeMilliseconds = view.frame_ms,
        .cameraNear = view.near_plane,
        .cameraFar = view.far_plane,
        .cameraVerticalFovRadians = view.fov,
        .viewSpaceToMeters = 1.0f,
        .minLuminance = 0.0f,
        .maxLuminance = 1.0f,
        .transferFunction = FFX_VK_PORTABLE_TRANSFER_FUNCTION_SRGB,
        .reset = reset ? VK_TRUE : VK_FALSE,
        .frameId = g_frame_id,
    };
    bool made = false;
    if (const u64 issues = ffxVkPortableValidateFrameGenerationPrepareInfo(&g_create, &prepare) |
                           ffxVkPortableValidateFrameGenerationDispatchInfo(&g_create, &dispatch);
        issues != FFX_VK_PORTABLE_VALIDATION_NONE) {
        if (issues != g_logged_issues) {
            g_logged_issues = issues;
            LOG_ERROR(Render_Vulkan,
                      "GR2port frame generation: FSR 3.1.4 rejects the frame ({:#x})", issues);
        }
    } else if (const FfxVkPortableResult prepared =
                   ffxVkPortableFrameGenerationContextPrepare(g_context, &prepare, &hudless);
               prepared != FFX_VK_PORTABLE_OK) {
        LogFailureOnce("the prepare", static_cast<s32>(prepared));
    } else if (const FfxVkPortableResult dispatched =
                   ffxVkPortableFrameGenerationContextRecordDispatch(g_context, &dispatch);
               dispatched != FFX_VK_PORTABLE_OK) {
        LogFailureOnce("the dispatch", static_cast<s32>(dispatched));
    } else {
        made = true;
    }
    return made;
}

// Motion Warp's frame from the scene's depth and motion, the picture without the HUD and the
// frame's picture through shown. If characters is true, the Character list drew into the frame. If
// sprites is true, the frame's sprites that move with their emitter drew into theirs. If behind is
// true, the frame copied the world behind the Character list.
void RecordWarp(vk::CommandBuffer cmd, vk::ImageView shown, bool characters, bool sprites,
                bool behind) {
    const auto& dl = g_device->dispatch;
    constexpr auto Compute = vk::PipelineStageFlagBits2::eComputeShader;
    constexpr auto General = vk::ImageLayout::eGeneral;
    const auto groups = [](vk::Extent2D extent) {
        return std::array{(extent.width + GroupPixels - 1) / GroupPixels,
                          (extent.height + GroupPixels - 1) / GroupPixels};
    };
    // Without this frame's sprites drawn into them, the sprites' images hold none.
    if (!sprites) {
        constexpr auto Clear = vk::PipelineStageFlagBits2::eClear;
        constexpr auto Write = vk::AccessFlagBits2::eTransferWrite;
        for (const vk::Image image : {g_sprites.image, g_sprite_depths.image}) {
            ImageBarrier(*g_device, cmd, image, vk::ImageLayout::eUndefined, General, Compute,
                         vk::AccessFlagBits2::eNone, Clear, Write);
            cmd.clearColorImage(
                image, General, vk::ClearColorValue{std::array{0.0f, 0.0f, 0.0f, 0.0f}},
                vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}, dl);
            ImageBarrier(*g_device, cmd, image, General, General, Clear, Write, Compute,
                         vk::AccessFlagBits2::eShaderSampledRead);
        }
    }
    // The last frame's tiles pass and warp read the nearest surfaces.
    for (const vk::Image image : {g_near.image, g_tiles.image, g_backs.image, g_glow.image}) {
        ImageBarrier(*g_device, cmd, image, vk::ImageLayout::eUndefined, General, Compute,
                     vk::AccessFlagBits2::eNone, Compute, vk::AccessFlagBits2::eShaderStorageWrite);
    }
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_near_pass.pipeline, dl);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, g_near_pass.layout, 0, g_near_set, {},
                           dl);
    // The frame's world, in the top left of the scene's images, takes the near image's top left.
    const u32 block = g_near_constants[0];
    const vk::Extent2D near_frame{(g_frame.width + block - 1) / block,
                                  (g_frame.height + block - 1) / block};
    const std::array<s32, 2> frame{static_cast<s32>(g_frame.width),
                                   static_cast<s32>(g_frame.height)};
    const std::array<s32, 2> near_size{static_cast<s32>(near_frame.width),
                                       static_cast<s32>(near_frame.height)};
    const NearPush near_push{.constants = g_near_constants,
                             .frame = frame,
                             .measured = Velocity::CharacterMotion() ? 1u : 0u};
    cmd.pushConstants(g_near_pass.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(near_push),
                      &near_push, dl);
    const auto near_groups = groups(near_frame);
    cmd.dispatch(near_groups[0], near_groups[1], 1, dl);
    ImageBarrier(*g_device, cmd, g_near.image, General, General, Compute,
                 vk::AccessFlagBits2::eShaderStorageWrite, Compute,
                 vk::AccessFlagBits2::eShaderSampledRead);
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_tiles_pass.pipeline, dl);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, g_tiles_pass.layout, 0, g_tiles_set, {},
                           dl);
    cmd.pushConstants(g_tiles_pass.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(near_size),
                      &near_size, dl);
    const auto tile_groups = groups({(near_frame.width + TileTexels - 1) / TileTexels,
                                     (near_frame.height + TileTexels - 1) / TileTexels});
    cmd.dispatch(tile_groups[0], tile_groups[1], 1, dl);
    for (const vk::Image image : {g_tiles.image, g_backs.image}) {
        ImageBarrier(*g_device, cmd, image, General, General, Compute,
                     vk::AccessFlagBits2::eShaderStorageWrite, Compute,
                     vk::AccessFlagBits2::eShaderSampledRead);
    }
    const WarpPush push{.share = g_share * g_camera_steadiness,
                        .characters = characters ? 1u : 0u,
                        .near_frame = near_size,
                        .frame = frame,
                        .behind = behind ? 1u : 0u,
                        .grade = g_grade_address,
                        .meter = Look::MeterAddress(),
                        .picture_lowest = g_picture_lowest,
                        .picture_highest = g_picture_highest};
    // The share of the bloom that is the Character list's, once for each texel of the near image.
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_glow_pass.pipeline, dl);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, g_glow_pass.layout, 0, g_warp_set, {},
                           dl);
    cmd.pushConstants(g_glow_pass.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push), &push,
                      dl);
    cmd.dispatch(near_groups[0], near_groups[1], 1, dl);
    ImageBarrier(*g_device, cmd, g_glow.image, General, General, Compute,
                 vk::AccessFlagBits2::eShaderStorageWrite, Compute,
                 vk::AccessFlagBits2::eShaderSampledRead);
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_warp_pass.pipeline, dl);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, g_warp_pass.layout, 0, g_warp_set, {},
                           dl);
    cmd.pushConstants(g_warp_pass.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push), &push,
                      dl);
    const std::array<vk::DescriptorImageInfo, 2> shown_infos{{
        {.imageView = shown, .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal},
        {.imageView = Look::BloomView(), .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal},
    }};
    std::array<vk::WriteDescriptorSet, 2> shown_writes{};
    for (u32 binding = 0; binding < shown_writes.size(); binding++) {
        shown_writes[binding] = {
            .dstBinding = binding,
            .descriptorCount = 1,
            .descriptorType = vk::DescriptorType::eCombinedImageSampler,
            .pImageInfo = &shown_infos[binding],
        };
    }
    cmd.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, g_warp_pass.layout, 1, shown_writes,
                             dl);
    cmd.dispatch((g_picture.width + GroupPixels - 1) / GroupPixels,
                 (g_picture.height + GroupPixels - 1) / GroupPixels, 1, dl);
}

// Whether the GPU runs FSR 3.1's frame generation, and which version runs.
bool StartFsr(const Device& device) {
    const vk::PhysicalDeviceFeatures features = device.gpu.getFeatures(device.dispatch);
    const auto properties =
        device.gpu
            .getProperties2<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceVulkan11Properties>(
                device.dispatch);
    const auto& vk11 = properties.get<vk::PhysicalDeviceVulkan11Properties>();
    // The FidelityFX calls go through the dispatcher, which Upscaler::Start sets only with an
    // upscaler chosen.
    Gr2Fsr3::SetDispatcher(device.dispatch);
    Gr2Fsr3::SetPipelineCache(static_cast<VkPipelineCache>(device.pipeline_cache));
    FfxVkPortableDeviceCapabilities caps{.structSize = sizeof(caps)};
    if (ffxVkPortableQueryDeviceCapabilities(static_cast<VkPhysicalDevice>(device.gpu), &caps) !=
            FFX_VK_PORTABLE_OK ||
        caps.fsr3FrameGenerationPrerequisites != VK_TRUE ||
        features.shaderStorageImageWriteWithoutFormat == VK_FALSE ||
        features.shaderStorageImageReadWithoutFormat == VK_FALSE ||
        !device.storage_extended_formats ||
        !(vk11.subgroupSupportedStages & vk::ShaderStageFlagBits::eCompute) ||
        (vk11.subgroupSupportedOperations & SubgroupOperations) != SubgroupOperations) {
        LOG_WARNING(Render_Vulkan, "GR2port frame generation: the GPU cannot run FSR 3.1's frame "
                                   "generation; it stays off");
        return false;
    }
    const bool fsr316_chosen = Settings::Get().graphics.frame_generation_version ==
                               Settings::FrameGenerationVersion::Fsr316;
    g_fsr316 = fsr316_chosen && Upscaler::ComputeDerivatives();
    if (fsr316_chosen && !g_fsr316) {
        LOG_INFO(Render_Vulkan, "GR2port frame generation: the device takes no derivatives in "
                                "compute shaders, which FSR 3.1.6 needs; FSR 3.1.4 runs");
    } else if (g_fsr316 && !MakeDepthPass(device)) {
        g_fsr316 = false;
        LOG_ERROR(Render_Vulkan,
                  "GR2port frame generation: FSR 3.1.6's depth pass was not made; FSR 3.1.4 runs");
    }
    return true;
}

// Sets the darkest and the brightest colours of the picture the grade's Composite makes
// (composite.glsl), a step of 8 bits wider for the picture's rounding: each channel's curve at its
// segments' ends and where a segment turns, sRGB encoded.
void SetPictureRange(const Scene::Grade& grade) {
    const auto encode = [](float c) {
        return c < 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    };
    for (u32 channel = 0; channel < 3; channel++) {
        const auto& knots = grade.knots[channel];
        float lowest = std::max(knots[0], 0.0f);
        float highest = lowest;
        for (int segment = 0; segment < 6; segment++) {
            const float p0 = knots[std::max(segment - 1, 0)];
            const float p1 = knots[segment];
            const float p2 = knots[segment + 1];
            const float p3 = knots[std::min(segment + 2, 6)];
            const float a = p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3;
            const float b = 1.5f * (p1 - p2) + 0.5f * (p3 - p0);
            const float c = 0.5f * (p2 - p0);
            // The segment's ends and the places where its slope c + 2ax + 3bx^2 is 0.
            std::array<float, 4> places{0.0f, 1.0f, -1.0f, -1.0f};
            if (b != 0.0f) {
                const float d = a * a - 3.0f * b * c;
                if (d >= 0.0f) {
                    places[2] = (-a + std::sqrt(d)) / (3.0f * b);
                    places[3] = (-a - std::sqrt(d)) / (3.0f * b);
                }
            } else if (a != 0.0f) {
                places[2] = -c / (2.0f * a);
            }
            for (const float x : places) {
                if (x >= 0.0f && x <= 1.0f) {
                    const float curved = std::max(p1 + x * (c + x * (a + x * b)), 0.0f);
                    lowest = std::min(lowest, curved);
                    highest = std::max(highest, curved);
                }
            }
        }
        g_picture_lowest[channel] = std::max(encode(lowest) - 1.0f / 255.0f, 0.0f);
        g_picture_highest[channel] = std::min(encode(highest) + 1.0f / 255.0f, 1.0f);
    }
}

} // namespace

void Start(const Device& device, Memory& memory, vk::Extent2D render, vk::Extent2D picture) {
    g_device = &device;
    g_memory = &memory;
    if (!Settings::Get().graphics.frame_generation) {
        return;
    }
    g_warp = Settings::Get().graphics.frame_generation_version ==
             Settings::FrameGenerationVersion::MotionWarp;
    if (g_warp && !MakeWarpPasses(device)) {
        LOG_ERROR(Render_Vulkan,
                  "GR2port frame generation: Motion Warp's passes were not made; it stays off");
        return;
    }
    if (!g_warp && !StartFsr(device)) {
        return;
    }
    g_runs = true;
    g_frame_rate = std::max(Settings::Get().game.frame_rate, 1u);
    g_interval.store(
        (std::chrono::duration_cast<Clock::duration>(std::chrono::seconds{1}) / g_frame_rate)
            .count(),
        std::memory_order_relaxed);
    // Made before the game starts for the picture the game will name, so the pipelines go into the
    // pipeline cache; the scene's first resize keeps the context.
    Make(render, picture);
}

void DeviceGone() {
    Free();
    g_runs = false;
    g_sampler = nullptr;
    g_layout = nullptr;
    g_pool = nullptr;
    g_set = nullptr;
    g_depth_pass = {};
    g_nearest = nullptr;
    g_linear = nullptr;
    g_near_layout = nullptr;
    g_tiles_layout = nullptr;
    g_warp_layout = nullptr;
    g_shown_layout = nullptr;
    g_behind_layout = nullptr;
    g_character_layout = nullptr;
    g_characters = false;
    g_warp_pool = nullptr;
    g_near_set = nullptr;
    g_tiles_set = nullptr;
    g_warp_set = nullptr;
    g_near_pass = {};
    g_tiles_pass = {};
    g_glow_pass = {};
    g_warp_pass = {};
    g_behind_pass = {};
}

bool Made() {
    return g_context_316 != nullptr || g_context != nullptr || (g_warp && g_output.image);
}

void Resize(vk::Extent2D render, vk::Extent2D picture, vk::ImageView depth,
            vk::ImageView character_depth) {
    if (!g_runs) {
        return;
    }
    if (!Made() || render != g_render || picture != g_picture) {
        if (!Make(render, picture)) {
            return;
        }
    }
    g_reset = true;
    g_copied = false;
    Textures::SetExternal(Scene::GeneratedHandle, g_output.view);
    if (g_warp) {
        g_scene_depth = depth;
        WriteWarpSets(depth, character_depth);
        return;
    }
    if (g_context_316 == nullptr) {
        return;
    }
    // The scene's depth image is made again with each resize.
    const vk::DescriptorImageInfo scene_info{
        .imageView = depth, .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal};
    const vk::DescriptorImageInfo depth_info{.imageView = g_depth.view,
                                             .imageLayout = vk::ImageLayout::eGeneral};
    const std::array<vk::WriteDescriptorSet, 2> writes{{
        {
            .dstSet = g_set,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = vk::DescriptorType::eCombinedImageSampler,
            .pImageInfo = &scene_info,
        },
        {
            .dstSet = g_set,
            .dstBinding = 1,
            .descriptorCount = 1,
            .descriptorType = vk::DescriptorType::eStorageImage,
            .pImageInfo = &depth_info,
        },
    }};
    g_device->device.updateDescriptorSets(writes, {}, g_device->dispatch);
}

bool Presents(bool hdr) {
    const bool presents = Made() && !hdr;
    if (Made() && g_logged_presents != presents) {
        g_logged_presents = presents;
        if (presents) {
            LOG_INFO(Render_Vulkan,
                     "GR2port frame generation: on, a generated frame {} each of the game's {} "
                     "fps at {:.2f} Hz",
                     g_warp ? "after" : "before", g_frame_rate, Vblank::RefreshRate());
        } else {
            LOG_INFO(Render_Vulkan, "GR2port frame generation: paused, the window is HDR");
        }
    }
    if (!presents) {
        g_reset = true;
    }
    return presents;
}

void CopyHudless(vk::CommandBuffer cmd, vk::Image picture, vk::Extent2D extent) {
    g_copied = false;
    if (!Made() || extent != g_picture) {
        return;
    }
    const auto& dl = g_device->dispatch;
    constexpr auto Copy = vk::PipelineStageFlagBits2::eCopy;
    constexpr auto Color = vk::ImageAspectFlagBits::eColor;
    ImageBarrier(*g_device, cmd, picture, vk::ImageLayout::eShaderReadOnlyOptimal,
                 vk::ImageLayout::eTransferSrcOptimal,
                 vk::PipelineStageFlagBits2::eColorAttachmentOutput |
                     vk::PipelineStageFlagBits2::eFragmentShader,
                 vk::AccessFlagBits2::eColorAttachmentWrite, Copy,
                 vk::AccessFlagBits2::eTransferRead);
    // The last frame's interpolation read the copy.
    ImageBarrier(*g_device, cmd, g_hudless.image, vk::ImageLayout::eUndefined,
                 vk::ImageLayout::eTransferDstOptimal, vk::PipelineStageFlagBits2::eComputeShader,
                 vk::AccessFlagBits2::eNone, Copy, vk::AccessFlagBits2::eTransferWrite);
    const vk::ImageCopy region{
        .srcSubresource = {Color, 0, 0, 1},
        .dstSubresource = {Color, 0, 0, 1},
        .extent = {extent.width, extent.height, 1},
    };
    cmd.copyImage(picture, vk::ImageLayout::eTransferSrcOptimal, g_hudless.image,
                  vk::ImageLayout::eTransferDstOptimal, region, dl);
    // The screen drawing draws into the back buffer next.
    ImageBarrier(*g_device, cmd, picture, vk::ImageLayout::eTransferSrcOptimal,
                 vk::ImageLayout::eShaderReadOnlyOptimal, Copy, vk::AccessFlagBits2::eNone,
                 vk::PipelineStageFlagBits2::eFragmentShader,
                 vk::AccessFlagBits2::eShaderSampledRead);
    ImageBarrier(*g_device, cmd, g_hudless.image, vk::ImageLayout::eTransferDstOptimal,
                 vk::ImageLayout::eShaderReadOnlyOptimal, Copy, vk::AccessFlagBits2::eTransferWrite,
                 vk::PipelineStageFlagBits2::eComputeShader,
                 vk::AccessFlagBits2::eShaderSampledRead);
    g_copied = true;
}

const Image* Hudless() {
    return g_copied ? &g_hudless : nullptr;
}

bool GeneratedFirst() {
    return !g_warp;
}

bool Warps() {
    return g_warp;
}

std::optional<SpriteMotionTarget> BeginSpriteMotion() {
    if (!g_warp || !g_sprites.image) {
        return std::nullopt;
    }
    g_sprites_drawn = true;
    return SpriteMotionTarget{g_sprites.image, g_sprites.view, g_sprite_depths.image,
                              g_sprite_depths.view};
}

bool CopiesBehind() {
    return g_warp && g_behind.image && Velocity::CharacterMotion();
}

void CopyBehind(vk::CommandBuffer cmd, vk::Image scene, vk::ImageView scene_view,
                vk::Extent2D extent, u64 packet_address, const u8* packet) {
    const auto& dl = g_device->dispatch;
    constexpr auto Output = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
    constexpr auto Compute = vk::PipelineStageFlagBits2::eComputeShader;
    constexpr auto Attachment = vk::ImageLayout::eColorAttachmentOptimal;
    constexpr auto ReadOnly = vk::ImageLayout::eShaderReadOnlyOptimal;
    constexpr auto General = vk::ImageLayout::eGeneral;
    constexpr auto Written = vk::AccessFlagBits2::eColorAttachmentWrite;
    constexpr auto Drawn =
        vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite;
    // The last frame's warp read the copy, which keeps nothing outside the blocks copied.
    ImageBarrier(*g_device, cmd, g_behind.image, vk::ImageLayout::eUndefined, General, Compute,
                 vk::AccessFlagBits2::eNone, Compute, vk::AccessFlagBits2::eShaderStorageWrite);
    ImageBarrier(*g_device, cmd, scene, Attachment, ReadOnly, Output, Written, Compute,
                 vk::AccessFlagBits2::eShaderSampledRead);
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_behind_pass.pipeline, dl);
    const std::array<vk::DescriptorImageInfo, 3> infos{{
        {.imageView = scene_view, .imageLayout = ReadOnly},
        {.imageView = g_behind.view, .imageLayout = General},
        {.imageView = Velocity::CharacterBlocksView(), .imageLayout = General},
    }};
    std::array<vk::WriteDescriptorSet, 3> writes{};
    for (u32 binding = 0; binding < writes.size(); binding++) {
        writes[binding] = {
            .dstBinding = binding,
            .descriptorCount = 1,
            .descriptorType = binding == 0 ? vk::DescriptorType::eCombinedImageSampler
                                           : vk::DescriptorType::eStorageImage,
            .pImageInfo = &infos[binding],
        };
    }
    cmd.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, g_behind_pass.layout, 0, writes, dl);
    constexpr u32 Block = Velocity::CharacterBlockPixels;
    const float reach = BehindReach * static_cast<float>(extent.width) + BehindPixels;
    const BehindPush push{
        .frame = {static_cast<s32>(extent.width), static_cast<s32>(extent.height)},
        .reach = static_cast<s32>(std::ceil(reach / static_cast<float>(Block))),
    };
    cmd.pushConstants(g_behind_pass.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push),
                      &push, dl);
    cmd.dispatch((extent.width + Block - 1) / Block, (extent.height + Block - 1) / Block, 1, dl);
    ImageBarrier(*g_device, cmd, scene, ReadOnly, Attachment, Compute, vk::AccessFlagBits2::eNone,
                 Output, Drawn);
    ImageBarrier(*g_device, cmd, g_behind.image, General, ReadOnly, Compute,
                 vk::AccessFlagBits2::eShaderStorageWrite, Compute,
                 vk::AccessFlagBits2::eShaderSampledRead);
    g_behind_copied = true;
    g_grade_address = packet_address + Scene::GradeOffset;
    Scene::Grade grade;
    std::memcpy(&grade, packet + Scene::GradeOffset, sizeof(grade));
    SetPictureRange(grade);
}

vk::DescriptorSetLayout CharacterSetLayout() {
    return g_character_layout;
}

std::optional<float> BeginCharacters(vk::CommandBuffer cmd, vk::PipelineLayout layout,
                                     vk::Extent2D picture_extent) {
    if (!g_warp || !Made() || !g_copied || picture_extent != g_picture) {
        return std::nullopt;
    }
    PlanPresents();
    const auto& dl = g_device->dispatch;
    constexpr auto Fragment = vk::PipelineStageFlagBits2::eFragmentShader;
    constexpr auto Output = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
    constexpr auto Tests = vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                           vk::PipelineStageFlagBits2::eLateFragmentTests;
    constexpr auto DepthWrites = vk::AccessFlagBits2::eDepthStencilAttachmentRead |
                                 vk::AccessFlagBits2::eDepthStencilAttachmentWrite;
    // The scene's depth passes, the copy and the screen drawing wrote what the characters read.
    const vk::MemoryBarrier2 written{
        .srcStageMask = Tests | Output | vk::PipelineStageFlagBits2::eCopy,
        .srcAccessMask = vk::AccessFlagBits2::eDepthStencilAttachmentWrite |
                         vk::AccessFlagBits2::eColorAttachmentWrite |
                         vk::AccessFlagBits2::eTransferWrite,
        .dstStageMask = Fragment,
        .dstAccessMask = vk::AccessFlagBits2::eShaderSampledRead,
    };
    cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &written}, dl);
    // The last frame's present read the generated frame, and its warp the characters' depth.
    ImageBarrier(*g_device, cmd, g_output.image, vk::ImageLayout::eUndefined,
                 vk::ImageLayout::eColorAttachmentOptimal, Fragment, vk::AccessFlagBits2::eNone,
                 Output, vk::AccessFlagBits2::eColorAttachmentWrite);
    ImageBarrier(*g_device, cmd, g_drawn.image, vk::ImageLayout::eUndefined,
                 vk::ImageLayout::eDepthStencilAttachmentOptimal,
                 vk::PipelineStageFlagBits2::eComputeShader, vk::AccessFlagBits2::eNone, Tests,
                 DepthWrites, vk::ImageAspectFlagBits::eDepth);
    // The warp reads the colour only where the characters' depth holds one.
    const vk::RenderingAttachmentInfo colour{
        .imageView = g_output.view,
        .imageLayout = vk::ImageLayout::eColorAttachmentOptimal,
        .loadOp = vk::AttachmentLoadOp::eDontCare,
        .storeOp = vk::AttachmentStoreOp::eStore,
    };
    const vk::RenderingAttachmentInfo depth{
        .imageView = g_drawn.view,
        .imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
        .loadOp = vk::AttachmentLoadOp::eClear,
        .storeOp = vk::AttachmentStoreOp::eStore,
        .clearValue = {.depthStencil = {.depth = 0.0f}},
    };
    cmd.beginRendering({.renderArea = {{0, 0}, g_picture},
                        .layerCount = 1,
                        .colorAttachmentCount = 1,
                        .pColorAttachments = &colour,
                        .pDepthAttachment = &depth},
                       dl);
    PushCharacterSet(cmd, layout);
    g_characters = true;
    return g_share;
}

void PushCharacterSet(vk::CommandBuffer cmd, vk::PipelineLayout layout) {
    const std::array<vk::DescriptorImageInfo, 2> inputs{{
        {.imageView = g_hudless.view, .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal},
        {.imageView = g_scene_depth, .imageLayout = vk::ImageLayout::eDepthStencilReadOnlyOptimal},
    }};
    std::array<vk::WriteDescriptorSet, 2> writes{};
    for (u32 binding = 0; binding < writes.size(); binding++) {
        writes[binding] = {
            .dstBinding = binding,
            .descriptorCount = 1,
            .descriptorType = vk::DescriptorType::eCombinedImageSampler,
            .pImageInfo = &inputs[binding],
        };
    }
    cmd.pushDescriptorSetKHR(vk::PipelineBindPoint::eGraphics, layout, 1, writes,
                             g_device->dispatch);
}

void SetCameraSteadiness(float steadiness) {
    g_camera_steadiness = steadiness;
}

float CameraSteadiness() {
    return g_camera_steadiness;
}

void EndCharacters(vk::CommandBuffer cmd) {
    cmd.endRendering(g_device->dispatch);
    // The warp keeps the characters' pixels and reads their depth.
    ImageBarrier(
        *g_device, cmd, g_output.image, vk::ImageLayout::eColorAttachmentOptimal,
        vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eColorAttachmentOutput,
        vk::AccessFlagBits2::eColorAttachmentWrite, vk::PipelineStageFlagBits2::eComputeShader,
        vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite);
    ImageBarrier(*g_device, cmd, g_drawn.image, vk::ImageLayout::eDepthStencilAttachmentOptimal,
                 vk::ImageLayout::eShaderReadOnlyOptimal,
                 vk::PipelineStageFlagBits2::eLateFragmentTests,
                 vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
                 vk::PipelineStageFlagBits2::eComputeShader,
                 vk::AccessFlagBits2::eShaderSampledRead, vk::ImageAspectFlagBits::eDepth);
}

void SetTimed(bool timed) {
    g_timed = timed;
}

void SetFrameExtent(vk::Extent2D extent) {
    g_frame = extent;
}

bool Record(vk::CommandBuffer cmd, u64 frame, u64 completed, vk::Image depth, vk::Image motion,
            vk::Image picture, vk::ImageView picture_view, vk::Extent2D picture_extent,
            bool world) {
    const bool characters = std::exchange(g_characters, false);
    const bool sprites = std::exchange(g_sprites_drawn, false);
    const bool behind = std::exchange(g_behind_copied, false);
    PlanPresents();
    // FSR 3.1.6 lets go of the image views of the frames the GPU is done with.
    std::optional<u64> retired;
    while (!g_kept.empty() && g_kept.front().second <= completed) {
        retired = g_kept.front().first;
        g_kept.pop_front();
    }
    if (retired) {
        ffxVkFsr3_3_1_6FrameGenerationContextRetireFrame(g_context_316, *retired);
    }
    if (!Made() || !g_copied || picture_extent != g_picture) {
        g_copied = false;
        g_reset = true;
        return false;
    }
    g_copied = false;
    // Motion Warp moves the world alone: a frame without one of its own shows again.
    if (g_warp && !world) {
        return false;
    }
    constexpr auto Compute = vk::PipelineStageFlagBits2::eComputeShader;
    constexpr auto Fragment = vk::PipelineStageFlagBits2::eFragmentShader;
    constexpr auto Read = vk::AccessFlagBits2::eShaderSampledRead;
    constexpr auto Depth = vk::ImageAspectFlagBits::eDepth;
    const Upscaler::View view = Upscaler::FrameView();
    // Without a world of its own the frame keeps the last world's camera, unmoved.
    const Upscaler::Offset jitter = world ? Upscaler::Jitter() : Upscaler::Offset{};
    const bool reset = g_reset || (world && view.cut);
    if (!world && !g_still_cleared) {
        ClearStill(cmd);
        g_still_cleared = true;
    }
    // The passes read the depth as a compute shader's sampled image and the back buffer after the
    // screen drawing; the last frame's present read the output.
    if (world) {
        ImageBarrier(*g_device, cmd, depth, vk::ImageLayout::eDepthStencilReadOnlyOptimal,
                     vk::ImageLayout::eShaderReadOnlyOptimal,
                     vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                         vk::PipelineStageFlagBits2::eLateFragmentTests | Fragment,
                     vk::AccessFlagBits2::eNone, Compute, Read, Depth);
    }
    ImageBarrier(*g_device, cmd, picture, vk::ImageLayout::eShaderReadOnlyOptimal,
                 vk::ImageLayout::eShaderReadOnlyOptimal,
                 vk::PipelineStageFlagBits2::eColorAttachmentOutput,
                 vk::AccessFlagBits2::eColorAttachmentWrite, Compute, Read);
    // EndCharacters left the characters' frame in the general layout.
    if (!characters) {
        ImageBarrier(*g_device, cmd, g_output.image, vk::ImageLayout::eUndefined,
                     vk::ImageLayout::eGeneral, Fragment, vk::AccessFlagBits2::eNone, Compute,
                     vk::AccessFlagBits2::eShaderStorageWrite);
    }
    const vk::Image moved = world ? motion : g_still_motion.image;
    bool made = true;
    if (g_warp) {
        RecordWarp(cmd, picture_view, characters, sprites, behind);
    } else {
        made = g_context_316 != nullptr
                   ? RecordFsr316(cmd, moved, picture, view, jitter, reset, world)
                   : RecordFsr314(cmd, world ? depth : g_still_depth.image, moved, picture, view,
                                  jitter, reset, world ? g_frame : g_render);
    }
    if (g_context_316 != nullptr) {
        g_kept.emplace_back(g_frame_id, frame);
    }
    g_frame_id++;
    if (world) {
        ImageBarrier(*g_device, cmd, depth, vk::ImageLayout::eShaderReadOnlyOptimal,
                     vk::ImageLayout::eDepthStencilReadOnlyOptimal, Compute,
                     vk::AccessFlagBits2::eNone,
                     vk::PipelineStageFlagBits2::eEarlyFragmentTests | Fragment,
                     vk::AccessFlagBits2::eDepthStencilAttachmentRead | Read, Depth);
    }
    // The next frame's screen drawing writes the back buffer after these reads.
    ImageBarrier(*g_device, cmd, picture, vk::ImageLayout::eShaderReadOnlyOptimal,
                 vk::ImageLayout::eShaderReadOnlyOptimal, Compute, vk::AccessFlagBits2::eNone,
                 Fragment, Read);
    ImageBarrier(*g_device, cmd, g_output.image, vk::ImageLayout::eGeneral,
                 vk::ImageLayout::eShaderReadOnlyOptimal, Compute,
                 vk::AccessFlagBits2::eShaderStorageWrite, Fragment, Read);
    g_reset = !made;
    return made && !reset;
}

void WaitHalfFrame(Clock::time_point presented) {
    ObserveFrame(presented);
    const Clock::duration wait = presented + std::min(Interval() / 2, MaxHalfFrame) - Clock::now();
    if (wait > Clock::duration::zero()) {
        Common::AccurateSleep(std::chrono::duration_cast<std::chrono::nanoseconds>(wait), nullptr,
                              false);
    }
}

namespace {

// A frame whose two presents the thread of the paced presents makes.
struct PacedFrame {
    Swapchain* swapchain = nullptr;
    vk::Fence done;
    u32 generated = 0;
    u32 index = 0;
    u64 low_latency = 0;
    bool reflex = false;
    bool generated_first = true;
    // Timed: the second present shows offset after the first.
    bool timed = false;
    Clock::duration offset{};
};

std::mutex g_paced_mutex;
std::condition_variable g_paced_moved;
// The frames handed over whose presents are not done, the oldest first.
std::deque<PacedFrame> g_paced;
// The frames handed over, and those of them whose fence the thread has waited for.
u64 g_handed = 0;
u64 g_fences_waited = 0;
// A present found that the swapchain needs creating.
bool g_paced_stale = false;

void PresentPaced() {
    Common::SetCurrentThreadName("GR2port Paced");
    for (;;) {
        PacedFrame frame;
        {
            std::unique_lock lock{g_paced_mutex};
            g_paced_moved.wait(lock, [] { return !g_paced.empty(); });
            frame = g_paced.front();
        }
        DeviceLost::Check(
            *g_device,
            g_device->device.waitForFences(frame.done, true, UINT64_MAX, g_device->dispatch),
            "the wait for the generated frame");
        const Clock::time_point shown = Clock::now();
        {
            std::scoped_lock lock{g_paced_mutex};
            g_fences_waited++;
        }
        g_paced_moved.notify_all();
        const u32 first = frame.generated_first ? frame.generated : frame.index;
        const u32 second = frame.generated_first ? frame.index : frame.generated;
        // Timed, both images go now, the second to show offset after the first; else the second
        // waits half a frame.
        const Clock::time_point first_shown =
            frame.timed ? frame.swapchain->NextShown(shown) : Clock::time_point{};
        LowLatency::BeforePresent(frame.low_latency);
        bool current = frame.swapchain->PresentPaced(first, frame.reflex ? frame.low_latency : 0);
        LowLatency::AfterPresent(frame.low_latency);
        Clock::time_point show_at{};
        if (frame.timed) {
            ObserveFrame(shown);
            // A refresh's leeway: the image shows at the first refresh at or after its time.
            show_at = first_shown + frame.offset - frame.swapchain->Refresh() / 2;
        } else {
            WaitHalfFrame(shown);
        }
        current = frame.swapchain->PresentPaced(second, 0, show_at) && current;
        {
            std::scoped_lock lock{g_paced_mutex};
            g_paced.pop_front();
            g_paced_stale = g_paced_stale || !current;
        }
        g_paced_moved.notify_all();
    }
}

} // namespace

void HandPresents(Swapchain& swapchain, vk::Fence done, u32 generated, u32 index, u64 low_latency,
                  bool reflex) {
    static std::once_flag started;
    std::call_once(started, [] { std::thread(PresentPaced).detach(); });
    {
        std::scoped_lock lock{g_paced_mutex};
        g_paced.push_back({
            .swapchain = &swapchain,
            .done = done,
            .generated = generated,
            .index = index,
            .low_latency = low_latency,
            .reflex = reflex,
            .generated_first = GeneratedFirst(),
            .timed = g_timed,
            .offset = g_offset,
        });
        g_handed++;
    }
    g_paced_moved.notify_all();
}

bool WaitPresents(u32 kept) {
    std::unique_lock lock{g_paced_mutex};
    g_paced_moved.wait(
        lock, [kept] { return kept == 0 ? g_paced.empty() : g_fences_waited + kept >= g_handed; });
    return !std::exchange(g_paced_stale, false);
}

} // namespace Gr2Port::FrameGeneration
