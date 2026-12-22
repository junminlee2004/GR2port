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
#include "graphics/gr2port/fog.h"
#include "graphics/gr2port/frame_generation.h"
#include "graphics/gr2port/look.h"
#include "graphics/gr2port/low_latency.h"
#include "graphics/gr2port/memory.h"
#include "graphics/gr2port/motion_blur.h"
#include "graphics/gr2port/pipeline.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/shaders/frame_generation_behind_comp.h"
#include "graphics/gr2port/shaders/frame_generation_depth_comp.h"
#include "graphics/gr2port/shaders/frame_generation_fronts_comp.h"
#include "graphics/gr2port/shaders/frame_generation_glow_comp.h"
#include "graphics/gr2port/shaders/frame_generation_ground_comp.h"
#include "graphics/gr2port/shaders/frame_generation_ground_spread_comp.h"
#include "graphics/gr2port/shaders/frame_generation_marks_comp.h"
#include "graphics/gr2port/shaders/frame_generation_near_comp.h"
#include "graphics/gr2port/shaders/frame_generation_smear_comp.h"
#include "graphics/gr2port/shaders/frame_generation_tiles_comp.h"
#include "graphics/gr2port/shaders/frame_generation_votes_comp.h"
#include "graphics/gr2port/shaders/frame_generation_warp_frag.h"
#include "graphics/gr2port/shaders/frame_generation_warp_world_frag.h"
#include "graphics/gr2port/shaders/fullscreen_window_vert.h"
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
// What each tile holds of the Character list: sums of its surfaces' motions.
constexpr vk::Format TileOwnsFormat = vk::Format::eR32G32B32A32Sfloat;
constexpr vk::Format VotesFormat = vk::Format::eR32Uint;
constexpr vk::Format MarksFormat = vk::Format::eR16Uint;
constexpr u32 TileTexels = 8;
// A cell of the ground's differences takes this many tiles each way
// (frame_generation_warp.comp's GroundTiles).
constexpr u32 GroundTiles = 2;
// Each of Motion Warp's nearest surfaces takes a block of the scene's pixels, as many along a side
// as fit a scene this wide into this many texels.
constexpr u32 NearWidth = 960;
// A surface's edge blends into what is behind it over a pixel of a frame 1920 pixels wide, which
// goes on with the surface: each of the nearest surfaces is the nearest that far around its block.
constexpr u32 NearReach = 1;
constexpr u32 NearReachWidth = 1920;
constexpr u32 MaxReach = 6;
constexpr u32 GroupPixels = 8;
// The groups' size in the warp's passes over the frame's pixels or its nearest surfaces: an Adreno
// 7xx starts threads by twice 64 of one group, and leaves half of what it starts for a group of 8
// by 8 empty.
constexpr u32 WideGroupPixels = 16;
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
// blocks of the scene with the nearest of each tile of them, where the Character list is around
// each tile, the nearest that goes on to each tile (the votes and the fronts), and the warp,
// which reads the frame's picture through a set of its own.
bool g_warp = false;
vk::Sampler g_nearest;
vk::Sampler g_linear;
vk::DescriptorSetLayout g_near_layout;
vk::DescriptorSetLayout g_tiles_layout;
vk::DescriptorSetLayout g_fronts_layout;
vk::DescriptorSetLayout g_marks_layout;
vk::DescriptorSetLayout g_warp_layout;
vk::DescriptorSetLayout g_shown_layout;
vk::DescriptorSetLayout g_smear_layout;
vk::DescriptorSetLayout g_behind_layout;
vk::DescriptorPool g_warp_pool;
vk::DescriptorSet g_near_set;
vk::DescriptorSet g_tiles_set;
vk::DescriptorSet g_fronts_set;
vk::DescriptorSet g_marks_set;
vk::DescriptorSet g_warp_set;
Pipeline g_near_pass;
Pipeline g_tiles_pass;
Pipeline g_votes_pass;
Pipeline g_fronts_pass;
Pipeline g_glow_pass;
// How the picture differs from the world behind the Character list on the ground of each cell of
// GroundTiles tiles each way, and the cells that take it from the cells around.
Pipeline g_ground_pass;
Pipeline g_ground_spread_pass;
Pipeline g_behind_pass;
Pipeline g_marks_pass;
// What the frame's motion blur spread of the Character list and its lines.
Pipeline g_smear_pass;
// The warp, a pixel program: into the generated picture, and into a window of g_window_format
// that shows the picture pixel for pixel (DrawWindow). g_to_window tells that the frame's warp is
// left to the window's pass; its push constants, the picture it shows the HUD of and the images
// EndWindow lets go of.
// The warp takes two draws: a small program shows the pixels that hold the world alone or a
// character that drew itself, the most of a picture, and drops the others, which the whole program
// then draws. g_warp_depth, as large as the picture and the window, keeps the second draw from the
// pixels the first showed.
struct WarpPasses {
    Pipeline world;
    Pipeline rest;
};
WarpPasses g_warp_pass;
WarpPasses g_window_pass;
Image g_warp_depth;
vk::Format g_window_format = vk::Format::eUndefined;
vk::Extent2D g_window_extent;
Turn g_window_turn = Turn::None;
bool g_to_window = false;
vk::ImageView g_window_shown;
vk::Image g_window_depth;
vk::Image g_window_picture;
Image g_near;
Image g_tiles;
// What each tile holds of the Character list (frame_generation_near.comp), and whether the tiles
// around each tile hold it (frame_generation_tiles.comp).
Image g_tile_owns;
Image g_tile_lists;
// For each cell of 2 by 2 tiles: the mean motion of its surfaces of the list
// (frame_generation_tiles.comp), and the list's motion around it, which the list's bloom moves by
// (frame_generation_fronts.comp).
Image g_cell_motions;
Image g_list_motions;
// For each tile, the nearest of the surfaces that go on to it as one number
// (frame_generation_fronts.comp's VOTE), and that surface.
Image g_votes;
Image g_fronts;
// For each texel of the near image, how much of the bloom there is the Character list's
// (frame_generation_warp.comp's GLOW).
Image g_glow;
Image g_ground;
// What each pixel of the picture holds of the Character list and its ink lines, for a frame of
// another size than the picture (frame_generation_marks.comp).
Image g_marks;
// The scene's pixels along a side of the block each nearest surface takes, and the pixels around
// the block it looks for the nearest surface in.
std::array<u32, 2> g_near_constants{};
// The sprites that move with their emitter, at the near image's size, in the general layout:
// their motion in x and y, and their reversed depth in z, 0 where none is
// (Particles::RecordSpriteMotion), and whether this frame's sprites were drawn into it.
Image g_sprites;
bool g_sprites_drawn = false;
// The world behind the Character list, at the scene's size: the scene's colour before the list
// draws, with the sky (CopyBehind), whether this frame copied it, and the address of the frame's
// grade, which tones it as the picture.
Image g_behind;
bool g_behind_copied = false;
// What the frame shows of the Character list and its ink lines, for each pixel of the scene
// (shaders/warp_carried.glsl): the copy of the world behind the list marks the list, and the
// outlines their lines.
Image g_carried;
constexpr vk::Format CarriedFormat = vk::Format::eR32Uint;
u64 g_grade_address = 0;
// The copy's frame: the addresses of its fog, 0 where the frame fogs nothing, and of its light,
// the velocity scale of its motion blur, 0 without one, and whether the blur is motion blur Low's.
u64 g_light_address = 0;
float g_blur_scale = 0.0f;
bool g_blur_low = false;
// The darkest and the brightest colours of the picture the grade's Composite makes, a step of 8
// bits wider (SetPictureRange).
std::array<float, 4> g_picture_lowest{};
std::array<float, 4> g_picture_highest{1.0f, 1.0f, 1.0f, 1.0f};
// Motion Warp's characters: the set of their pass's inputs, their colour and depth in the
// generated frame, whether they drew into this frame's, and the views of the scene's and the
// characters' depth.
vk::DescriptorSetLayout g_character_layout;
Image g_drawn_colour;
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
// The address of the packet of the frame's world.
u64 g_packet_address = 0;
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
// Character list, whether its bloom kept the list's change apart, the addresses of the frame's
// grade and of the meter's state, the picture's range, the address of the frame's light, its
// motion blur's scale and whether the blur is Low's, whether the outlines marked their lines,
// whether the marks' image holds the frame's marks, and the target's first pixel of the picture.
struct WarpPush {
    float share;
    u32 characters;
    std::array<s32, 2> near_frame;
    std::array<s32, 2> frame;
    u32 behind;
    u32 list_bloom;
    u64 grade;
    u64 meter;
    std::array<float, 4> picture_lowest;
    std::array<float, 4> picture_highest;
    u64 light;
    float blur_scale;
    u32 blur_low;
    u32 inked;
    u32 marked;
    std::array<s32, 2> window_offset;
    Ui::ContrastSaturation contrast_saturation;
};
WarpPush g_window_push;
// The nearest surfaces' push constants: FrameNear, the frame's size, whether the
// characters' motion is measured, whether the frame's fog left its shapes, whether its sprites
// drew their motion, whether the motion's image stands in for the marks no Velocity::MotionMarked
// leaves, and the addresses of the frame's fog and light.
struct NearPush {
    std::array<u32, 2> constants;
    std::array<s32, 2> frame;
    u32 measured;
    u32 fog_moves;
    u32 sprites;
    u32 motion_filled;
    u64 fog;
    u64 light;
};
// The fronts' push constants: the size of the frame's nearest surfaces, the share, and the cells
// of 2 by 2 tiles each way that a cell takes the Character list's motion from.
struct FrontsPush {
    std::array<s32, 2> near_frame;
    float share;
    s32 list_reach;
};
// The picture's marks' push constants: the size of the frame's nearest surfaces, the frame's size,
// and whether the picture is the frame scaled with Catmull-Rom.
struct MarksPush {
    std::array<s32, 2> near_frame;
    std::array<s32, 2> frame;
    u32 spread;
};
// The motion blur's marks' push constants: the size of the frame's nearest surfaces, the frame's
// size, the picture's, whether the blur is motion blur Low's and whether the pass is the second
// one (frame_generation_smear.comp).
struct SmearPush {
    std::array<s32, 2> near_frame;
    std::array<s32, 2> frame;
    std::array<float, 2> picture;
    u32 low;
    u32 second;
};
// The world behind the Character list's push constants: the frame's size, the blocks each way a
// block looks for one where a character may show, what the warp reads around a pixel of the list
// (frame_generation_behind.comp's SquaresRead), whether the frame fogs the scene, and the
// addresses of the frame's light and fog.
struct BehindPush {
    std::array<s32, 2> frame;
    s32 reach;
    s32 near_pixels;
    s32 tile_pixels;
    s32 filter_pixels;
    u32 fogged;
    u32 padding = 0;
    u64 light;
    u64 fog;
};
// The warp reads the world behind the Character list, and what the frame shows of the list
// (warp_carried.glsl), around a pixel where the list shows: at a place of the tiles around the
// nearest surface that is the list's there (frame_generation_warp.comp's MarksAt) or of a cell of
// the ground's differences with one of those tiles, then BehindPixels more for its filter and the
// taps of the frame's motion blur, which reach 10 pixels.
constexpr u32 BehindPixels = 12;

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
    g_memory->Destroy(g_behind);
    g_memory->Destroy(g_carried);
    g_memory->Destroy(g_tiles);
    g_memory->Destroy(g_tile_owns);
    g_memory->Destroy(g_tile_lists);
    g_memory->Destroy(g_cell_motions);
    g_memory->Destroy(g_list_motions);
    g_memory->Destroy(g_votes);
    g_memory->Destroy(g_fronts);
    g_memory->Destroy(g_glow);
    g_memory->Destroy(g_ground);
    g_memory->Destroy(g_marks);
    g_memory->Destroy(g_drawn_colour);
    g_memory->Destroy(g_drawn);
    g_memory->Destroy(g_warp_depth);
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

// The block and the reach of the nearest surfaces of a frame, which Dynamic Resolution draws
// smaller than the scene's images: the smallest block that fits the frame into the near image,
// and the reach of a frame that wide. Neither is more than the images' own, which the near pass
// was made for.
std::array<u32, 2> FrameNear(vk::Extent2D frame) {
    const u32 block = g_near_constants[0];
    const vk::Extent2D near{(g_render.width + block - 1) / block,
                            (g_render.height + block - 1) / block};
    const u32 frame_block = std::max({(frame.width + near.width - 1) / near.width,
                                      (frame.height + near.height - 1) / near.height, 1u});
    return {std::min(frame_block, block),
            std::clamp((NearReach * frame.width + NearReachWidth / 2) / NearReachWidth, 1u,
                       g_near_constants[1])};
}

// With the GPU idle: makes the depth of the warp's draws for a picture of picture and the window.
// False when there is none.
bool MakeWarpDepth(vk::Extent2D picture) {
    g_memory->Destroy(g_warp_depth);
    g_warp_depth = g_memory->CreateImage(WindowDepthFormat,
                                         {std::max(picture.width, g_window_extent.width),
                                          std::max(picture.height, g_window_extent.height)},
                                         vk::ImageUsageFlagBits::eDepthStencilAttachment,
                                         vk::ImageAspectFlagBits::eDepth);
    return static_cast<bool>(g_warp_depth.image);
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
            block, std::clamp((NearReach * render.width + NearReachWidth / 2) / NearReachWidth, 1u,
                              MaxReach)};
        const vk::Extent2D near{(render.width + block - 1) / block,
                                (render.height + block - 1) / block};
        // What a group gathers for all its texels (frame_generation_near.comp), a word for each
        // corner of 2 by 2 pixels, or for each pixel with a block of an odd count of them, as a
        // smaller frame's may be (FrameNear): as much of it as fits the shared memory beside the
        // texels' motions, the sums of each tile's rows and 3 words a tile.
        u32 held = 1;
        for (u32 pixels = 1; pixels <= block; pixels++) {
            const u32 span = (pixels + 2 * g_near_constants[1] + 1) & ~1u;
            const u32 corners = ((WideGroupPixels - 1) * pixels + span + 1) / 2;
            held = std::max(held, (pixels % 2 == 0 ? 1 : 4) * corners * corners);
        }
        constexpr u32 GroupThreads = WideGroupPixels * WideGroupPixels;
        constexpr u32 OtherWords = 2 * GroupThreads + 4 * GroupThreads / 8 + 3 * GroupThreads / 64;
        const u32 shared_bytes =
            g_device->gpu.getProperties(g_device->dispatch).limits.maxComputeSharedMemorySize;
        held = std::min(held, shared_bytes / u32{sizeof(u32)} - OtherWords);
        const vk::SpecializationMapEntry held_entry{.constantID = 0, .size = sizeof(u32)};
        const vk::SpecializationInfo held_info{
            .mapEntryCount = 1,
            .pMapEntries = &held_entry,
            .dataSize = sizeof(held),
            .pData = &held,
        };
        DestroyPipeline(*g_device, g_near_pass);
        g_near_pass = CreateComputePipeline(*g_device, FRAME_GENERATION_NEAR_COMP, sizeof(NearPush),
                                            std::array{g_near_layout}, &held_info);
        if (!g_near_pass.pipeline) {
            return false;
        }
        const vk::Extent2D tiles{(near.width + TileTexels - 1) / TileTexels,
                                 (near.height + TileTexels - 1) / TileTexels};
        g_near = g_memory->CreateImage(TilesFormat, near, Usage, vk::ImageAspectFlagBits::eColor);
        constexpr auto SpriteUsage = vk::ImageUsageFlagBits::eColorAttachment |
                                     vk::ImageUsageFlagBits::eSampled |
                                     vk::ImageUsageFlagBits::eTransferDst;
        g_sprites = g_memory->CreateImage(SpriteMotionFormat, near, SpriteUsage,
                                          vk::ImageAspectFlagBits::eColor);
        g_behind = g_memory->CreateImage(Look::SceneFormat, render,
                                         vk::ImageUsageFlagBits::eSampled |
                                             vk::ImageUsageFlagBits::eStorage |
                                             vk::ImageUsageFlagBits::eColorAttachment,
                                         vk::ImageAspectFlagBits::eColor);
        g_carried = g_memory->CreateImage(CarriedFormat, render,
                                          vk::ImageUsageFlagBits::eSampled |
                                              vk::ImageUsageFlagBits::eStorage,
                                          vk::ImageAspectFlagBits::eColor);
        g_tiles = g_memory->CreateImage(TilesFormat, tiles, Usage, vk::ImageAspectFlagBits::eColor);
        g_tile_owns =
            g_memory->CreateImage(TileOwnsFormat, tiles, Usage, vk::ImageAspectFlagBits::eColor);
        g_tile_lists =
            g_memory->CreateImage(TilesFormat, tiles, Usage, vk::ImageAspectFlagBits::eColor);
        const vk::Extent2D cells{(tiles.width + 1) / 2, (tiles.height + 1) / 2};
        g_cell_motions =
            g_memory->CreateImage(TilesFormat, cells, Usage, vk::ImageAspectFlagBits::eColor);
        g_list_motions =
            g_memory->CreateImage(TilesFormat, cells, Usage, vk::ImageAspectFlagBits::eColor);
        g_votes = g_memory->CreateImage(VotesFormat, tiles,
                                        vk::ImageUsageFlagBits::eStorage |
                                            vk::ImageUsageFlagBits::eTransferDst,
                                        vk::ImageAspectFlagBits::eColor);
        g_fronts =
            g_memory->CreateImage(TilesFormat, tiles, Usage, vk::ImageAspectFlagBits::eColor);
        g_glow = g_memory->CreateImage(TilesFormat, near, Usage, vk::ImageAspectFlagBits::eColor);
        // Two differences a cell, side by side.
        g_ground = g_memory->CreateImage(TilesFormat,
                                         {2 * ((tiles.width + GroundTiles - 1) / GroundTiles),
                                          (tiles.height + GroundTiles - 1) / GroundTiles},
                                         Usage, vk::ImageAspectFlagBits::eColor);
        g_marks =
            g_memory->CreateImage(MarksFormat, picture, Usage, vk::ImageAspectFlagBits::eColor);
        g_drawn_colour = g_memory->CreateImage(Ui::TargetFormat, picture,
                                               vk::ImageUsageFlagBits::eColorAttachment |
                                                   vk::ImageUsageFlagBits::eStorage,
                                               vk::ImageAspectFlagBits::eColor);
        g_drawn = g_memory->CreateImage(CharacterDepthFormat, picture,
                                        vk::ImageUsageFlagBits::eDepthStencilAttachment |
                                            vk::ImageUsageFlagBits::eSampled,
                                        vk::ImageAspectFlagBits::eDepth);
        MakeWarpDepth(picture);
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
    // Motion Warp draws into it.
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
        (g_warp ? !g_near.image || !g_sprites.image || !g_behind.image || !g_carried.image ||
                      !g_tiles.image || !g_tile_owns.image || !g_tile_lists.image ||
                      !g_cell_motions.image || !g_list_motions.image || !g_votes.image ||
                      !g_fronts.image || !g_glow.image || !g_ground.image || !g_marks.image ||
                      !g_drawn_colour.image || !g_drawn.image || !g_warp_depth.image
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

// Makes the warp's draws into an image of format, turned from the picture by turn.
WarpPasses MakeWarpDraws(const Device& device, vk::Format format, Turn turn) {
    const std::array sets{g_warp_layout, g_shown_layout};
    GraphicsPipelineInfo info{
        .vertex = FULLSCREEN_WINDOW_VERT,
        .fragment = FRAME_GENERATION_WARP_WORLD_FRAG,
        .color = format,
        .depth = WindowDepthFormat,
        .depth_test = true,
        .turn = turn,
        .push_constant_bytes = sizeof(WarpPush),
        .set_layouts = sets,
    };
    const Pipeline world = CreateGraphicsPipeline(device, info);
    info.fragment = FRAME_GENERATION_WARP_FRAG;
    info.depth_write = false;
    return {world, CreateGraphicsPipeline(device, info)};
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
    // The warp runs as a compute pass or as the window's pixel program (DrawWindow).
    constexpr vk::ShaderStageFlags Warp = Compute | vk::ShaderStageFlagBits::eFragment;
    constexpr auto Sampled = vk::DescriptorType::eCombinedImageSampler;
    constexpr auto Storage = vk::DescriptorType::eStorageImage;
    const std::array<vk::DescriptorSetLayoutBinding, 10> near_bindings{{
        {0, Sampled, 1, Compute, &g_nearest},
        {1, Sampled, 1, Compute, &g_nearest},
        {2, Storage, 1, Compute},
        {3, Sampled, 1, Compute, &g_nearest},
        {4, Sampled, 1, Compute, &g_nearest},
        {5, Sampled, 1, Compute, &g_nearest},
        {6, Sampled, 1, Compute, &g_linear},
        {7, Sampled, 1, Compute, &g_nearest},
        {8, Storage, 1, Compute},
        {9, Storage, 1, Compute},
    }};
    const std::array<vk::DescriptorSetLayoutBinding, 3> tiles_bindings{{
        {0, Sampled, 1, Compute, &g_nearest},
        {2, Storage, 1, Compute},
        {3, Storage, 1, Compute},
    }};
    const std::array<vk::DescriptorSetLayoutBinding, 6> fronts_bindings{{
        {0, Sampled, 1, Compute, &g_nearest},
        {1, Sampled, 1, Compute, &g_nearest},
        {2, Storage, 1, Compute},
        {3, Storage, 1, Compute},
        {4, Sampled, 1, Compute, &g_nearest},
        {5, Storage, 1, Compute},
    }};
    const std::array<vk::DescriptorSetLayoutBinding, 3> marks_bindings{{
        {0, Sampled, 1, Compute, &g_nearest},
        {1, Sampled, 1, Compute, &g_nearest},
        {2, Storage, 1, Compute},
    }};
    const std::array<vk::DescriptorSetLayoutBinding, 16> warp_bindings{{
        {0, Sampled, 1, Warp, &g_linear},
        {1, Sampled, 1, Warp, &g_nearest},
        {2, Sampled, 1, Warp, &g_nearest},
        {3, Storage, 1, Warp},
        {4, Sampled, 1, Warp, &g_nearest},
        {5, Sampled, 1, Warp, &g_nearest},
        {6, Sampled, 1, Warp, &g_nearest},
        {7, Sampled, 1, Warp, &g_nearest},
        {9, Sampled, 1, Warp, &g_linear},
        {10, Storage, 1, Compute},
        {11, Sampled, 1, Warp, &g_linear},
        {12, Storage, 1, Warp},
        {13, Sampled, 1, Warp, &g_nearest},
        {14, Storage, 1, Compute},
        {15, Sampled, 1, Warp, &g_nearest},
        {16, Sampled, 1, Warp, &g_linear},
    }};
    const std::array<vk::DescriptorSetLayoutBinding, 4> shown_bindings{{
        {0, Sampled, 1, Warp, &g_nearest},
        {1, Sampled, 1, Warp, &g_linear},
        {2, Sampled, 1, Warp, &g_nearest},
        {3, Sampled, 1, Warp, &g_linear},
    }};
    const std::array<vk::DescriptorSetLayoutBinding, 4> smear_bindings{{
        {0, Sampled, 1, Compute, &g_nearest},
        {1, Sampled, 1, Compute, &g_nearest},
        {2, Storage, 1, Compute},
        {3, Sampled, 1, Compute, &g_nearest},
    }};
    const std::array<vk::DescriptorSetLayoutBinding, 8> behind_bindings{{
        {0, Sampled, 1, Compute, &g_nearest},
        {1, Storage, 1, Compute},
        {2, Storage, 1, Compute},
        {3, Sampled, 1, Compute, &g_nearest},
        {4, Sampled, 1, Compute, &g_nearest},
        {5, Sampled, 1, Compute, &g_nearest},
        {6, Storage, 1, Compute},
        {7, Sampled, 1, Compute, &g_linear},
    }};
    constexpr auto Fragment = vk::ShaderStageFlagBits::eFragment;
    const std::array<vk::DescriptorSetLayoutBinding, 2> character_bindings{{
        {0, Sampled, 1, Fragment, &g_linear},
        {1, Sampled, 1, Fragment, &g_nearest},
    }};
    g_near_layout = CreateSetLayout(device, near_bindings);
    g_tiles_layout = CreateSetLayout(device, tiles_bindings);
    g_fronts_layout = CreateSetLayout(device, fronts_bindings);
    g_marks_layout = CreateSetLayout(device, marks_bindings);
    g_warp_layout = CreateSetLayout(device, warp_bindings);
    // The frame's picture, the bloom its tonemap added, the motion blur's tiles and the list's
    // part of the bloom are pushed with each frame.
    g_shown_layout = device.device
                         .createDescriptorSetLayout(
                             {.flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
                              .bindingCount = static_cast<u32>(shown_bindings.size()),
                              .pBindings = shown_bindings.data()},
                             nullptr, dl)
                         .value;
    // The motion blur's tiles are pushed with each frame it blurs.
    g_smear_layout = device.device
                         .createDescriptorSetLayout(
                             {.flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
                              .bindingCount = static_cast<u32>(smear_bindings.size()),
                              .pBindings = smear_bindings.data()},
                             nullptr, dl)
                         .value;
    // The scene's colour and depth the copy reads are pushed with each frame.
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
        {Sampled, 25},
        {Storage, 13},
    }};
    g_warp_pool = device.device
                      .createDescriptorPool({.maxSets = 5,
                                             .poolSizeCount = static_cast<u32>(sizes.size()),
                                             .pPoolSizes = sizes.data()},
                                            nullptr, dl)
                      .value;
    if (!g_nearest || !g_linear || !g_near_layout || !g_tiles_layout || !g_fronts_layout ||
        !g_marks_layout || !g_warp_layout || !g_shown_layout || !g_smear_layout ||
        !g_character_layout || !g_warp_pool) {
        return false;
    }
    const std::array layouts{g_near_layout, g_tiles_layout, g_warp_layout, g_fronts_layout,
                             g_marks_layout};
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
    g_fronts_set = sets[3];
    g_marks_set = sets[4];
    g_tiles_pass = CreateComputePipeline(device, FRAME_GENERATION_TILES_COMP,
                                         sizeof(std::array<s32, 2>), std::array{g_tiles_layout});
    g_votes_pass = CreateComputePipeline(device, FRAME_GENERATION_VOTES_COMP, sizeof(FrontsPush),
                                         std::array{g_fronts_layout});
    g_fronts_pass = CreateComputePipeline(device, FRAME_GENERATION_FRONTS_COMP, sizeof(FrontsPush),
                                          std::array{g_fronts_layout});
    g_glow_pass = CreateComputePipeline(device, FRAME_GENERATION_GLOW_COMP, sizeof(WarpPush),
                                        std::array{g_warp_layout, g_shown_layout});
    g_ground_pass = CreateComputePipeline(device, FRAME_GENERATION_GROUND_COMP, sizeof(WarpPush),
                                          std::array{g_warp_layout, g_shown_layout});
    g_ground_spread_pass =
        CreateComputePipeline(device, FRAME_GENERATION_GROUND_SPREAD_COMP, sizeof(WarpPush),
                              std::array{g_warp_layout, g_shown_layout});
    g_marks_pass = CreateComputePipeline(device, FRAME_GENERATION_MARKS_COMP, sizeof(MarksPush),
                                         std::array{g_marks_layout});
    g_smear_pass = CreateComputePipeline(device, FRAME_GENERATION_SMEAR_COMP, sizeof(SmearPush),
                                         std::array{g_smear_layout});
    g_warp_pass = MakeWarpDraws(device, Ui::TargetFormat, Turn::None);
    g_behind_pass = CreateComputePipeline(device, FRAME_GENERATION_BEHIND_COMP, sizeof(BehindPush),
                                          std::array{g_behind_layout});
    return g_tiles_pass.pipeline && g_votes_pass.pipeline && g_fronts_pass.pipeline &&
           g_glow_pass.pipeline && g_ground_pass.pipeline && g_ground_spread_pass.pipeline &&
           g_marks_pass.pipeline && g_smear_pass.pipeline && g_warp_pass.world.pipeline &&
           g_warp_pass.rest.pipeline && g_behind_pass.pipeline;
}

// Points Motion Warp's passes at the scene's depth through depth, the characters' through
// character_depth, the scene's and the characters' motion and the images Make made.
void WriteWarpSets(vk::ImageView depth, vk::ImageView character_depth) {
    constexpr auto General = vk::ImageLayout::eGeneral;
    constexpr auto ReadOnly = vk::ImageLayout::eShaderReadOnlyOptimal;
    const vk::DescriptorImageInfo depth_info{.imageView = depth, .imageLayout = ReadOnly};
    const vk::DescriptorImageInfo motion_info{.imageView = Velocity::MotionView(),
                                              .imageLayout = General};
    const vk::DescriptorImageInfo motion_marks_info{.imageView = Velocity::MotionMarksView(),
                                                    .imageLayout = General};
    const vk::DescriptorImageInfo near_written{.imageView = g_near.view, .imageLayout = General};
    const vk::DescriptorImageInfo sprites_info{.imageView = g_sprites.view, .imageLayout = General};
    const vk::DescriptorImageInfo fog_shapes_info{.imageView = Fog::MovingView(),
                                                  .imageLayout = General};
    const vk::DescriptorImageInfo blocks_info{.imageView = Velocity::CharacterBlocksView(),
                                              .imageLayout = General};
    const vk::DescriptorImageInfo tiles_written{.imageView = g_tiles.view, .imageLayout = General};
    const vk::DescriptorImageInfo tile_owns_written{.imageView = g_tile_owns.view,
                                                    .imageLayout = General};
    const vk::DescriptorImageInfo tile_lists_written{.imageView = g_tile_lists.view,
                                                     .imageLayout = General};
    const vk::DescriptorImageInfo cell_motions_written{.imageView = g_cell_motions.view,
                                                       .imageLayout = General};
    const vk::DescriptorImageInfo list_motions_written{.imageView = g_list_motions.view,
                                                       .imageLayout = General};
    const vk::DescriptorImageInfo votes_written{.imageView = g_votes.view, .imageLayout = General};
    const vk::DescriptorImageInfo fronts_written{.imageView = g_fronts.view,
                                                 .imageLayout = General};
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
    const vk::DescriptorImageInfo drawn_colour_info{.imageView = g_drawn_colour.view,
                                                    .imageLayout = General};
    const vk::DescriptorImageInfo marks_info{.imageView = g_marks.view, .imageLayout = General};
    const vk::DescriptorImageInfo behind_info{.imageView = g_behind.view, .imageLayout = ReadOnly};
    const vk::DescriptorImageInfo carried_info{.imageView = g_carried.view, .imageLayout = General};
    const vk::DescriptorImageInfo glow_info{.imageView = g_glow.view, .imageLayout = General};
    const vk::DescriptorImageInfo ground_info{.imageView = g_ground.view, .imageLayout = General};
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
        write(g_near_set, 6, fog_shapes_info, Sampled),
        write(g_near_set, 7, motion_marks_info, Sampled),
        write(g_near_set, 8, tiles_written, Storage),
        write(g_near_set, 9, tile_owns_written, Storage),
        write(g_tiles_set, 0, tile_owns_written, Sampled),
        write(g_tiles_set, 2, tile_lists_written, Storage),
        write(g_tiles_set, 3, cell_motions_written, Storage),
        write(g_fronts_set, 0, tiles_written, Sampled),
        write(g_fronts_set, 1, near_written, Sampled),
        write(g_fronts_set, 2, votes_written, Storage),
        write(g_fronts_set, 3, fronts_written, Storage),
        write(g_fronts_set, 4, cell_motions_written, Sampled),
        write(g_fronts_set, 5, list_motions_written, Storage),
        write(g_warp_set, 0, picture_info, Sampled),
        write(g_warp_set, 1, near_written, Sampled),
        write(g_warp_set, 2, fronts_written, Sampled),
        write(g_warp_set, 3, drawn_colour_info, Storage),
        write(g_warp_set, 4, tile_lists_written, Sampled),
        write(g_warp_set, 5, drawn_info, Sampled),
        write(g_warp_set, 6, depth_info, Sampled),
        write(g_warp_set, 7, carried_info, Sampled),
        write(g_warp_set, 9, behind_info, Sampled),
        write(g_warp_set, 10, glow_info, Storage),
        write(g_warp_set, 11, glow_info, Sampled),
        write(g_warp_set, 12, blocks_info, Storage),
        write(g_warp_set, 13, marks_info, Sampled),
        write(g_warp_set, 14, ground_info, Storage),
        write(g_warp_set, 15, ground_info, Sampled),
        write(g_warp_set, 16, list_motions_written, Sampled),
        write(g_marks_set, 0, carried_info, Sampled),
        write(g_marks_set, 1, tile_lists_written, Sampled),
        write(g_marks_set, 2, marks_info, Storage),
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
// After the passes of stage that read them: the scene's depth, if any, goes back to the layout the
// frame's later passes and the next frame's take it in, and the next frame's screen drawing
// writes the back buffer.
void Release(vk::CommandBuffer cmd, vk::Image depth, vk::Image picture,
             vk::PipelineStageFlags2 stage) {
    constexpr auto Fragment = vk::PipelineStageFlagBits2::eFragmentShader;
    constexpr auto Read = vk::AccessFlagBits2::eShaderSampledRead;
    if (depth) {
        ImageBarrier(*g_device, cmd, depth, vk::ImageLayout::eShaderReadOnlyOptimal,
                     vk::ImageLayout::eDepthStencilReadOnlyOptimal, stage,
                     vk::AccessFlagBits2::eNone,
                     vk::PipelineStageFlagBits2::eEarlyFragmentTests | Fragment,
                     vk::AccessFlagBits2::eDepthStencilAttachmentRead | Read,
                     vk::ImageAspectFlagBits::eDepth);
    }
    ImageBarrier(*g_device, cmd, picture, vk::ImageLayout::eShaderReadOnlyOptimal,
                 vk::ImageLayout::eShaderReadOnlyOptimal, stage, vk::AccessFlagBits2::eNone,
                 Fragment, Read);
}

// Makes the warp's draws for a window of g_window_format, once both it and the warp's layouts are
// known.
void MakeWindowPass() {
    if (!g_warp_layout || g_window_format == vk::Format::eUndefined) {
        return;
    }
    DestroyPipeline(*g_device, g_window_pass.world);
    DestroyPipeline(*g_device, g_window_pass.rest);
    g_window_pass = MakeWarpDraws(*g_device, g_window_format, g_window_turn);
}

// Outside rendering: the depth attachment of a rendering that DrawWarp draws in. The last frame's
// warp wrote and tested it.
vk::RenderingAttachmentInfo WarpDepth(vk::CommandBuffer cmd) {
    constexpr auto Tests = vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                           vk::PipelineStageFlagBits2::eLateFragmentTests;
    constexpr auto Write = vk::AccessFlagBits2::eDepthStencilAttachmentWrite;
    ImageBarrier(*g_device, cmd, g_warp_depth.image, vk::ImageLayout::eUndefined,
                 vk::ImageLayout::eDepthStencilAttachmentOptimal, Tests, Write, Tests,
                 vk::AccessFlagBits2::eDepthStencilAttachmentRead | Write,
                 vk::ImageAspectFlagBits::eDepth);
    return {
        .imageView = g_warp_depth.view,
        .imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
        .loadOp = vk::AttachmentLoadOp::eClear,
        .storeOp = vk::AttachmentStoreOp::eDontCare,
    };
}

// The set 1 of the warp's passes, pushed with each frame: the frame's picture, the bloom its
// tonemap added, the motion blur's tiles and what the list changes of the bloom.
struct ShownSet {
    std::array<vk::DescriptorImageInfo, 4> infos;
    std::array<vk::WriteDescriptorSet, 4> writes;
};

// Fills set with the frame the warp was left (g_window_shown).
void FillShown(ShownSet& set) {
    set.infos = {{
        {.imageView = g_window_shown, .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal},
        {.imageView = Look::BloomView(), .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal},
        // A frame without the blur reads no tile: the bloom stands in for the image.
        g_blur_scale != 0.0f
            ? vk::DescriptorImageInfo{.imageView = MotionBlur::NeighborView(),
                                      .imageLayout = vk::ImageLayout::eGeneral}
            : vk::DescriptorImageInfo{.imageView = Look::BloomView(),
                                      .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal},
        // A bloom that kept none of the list's light apart: the warp reads no texel of it.
        {.imageView = Look::ListBloomView() ? Look::ListBloomView() : Look::BloomView(),
         .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal},
    }};
    for (u32 binding = 0; binding < set.writes.size(); binding++) {
        set.writes[binding] = {
            .dstBinding = binding,
            .descriptorCount = 1,
            .descriptorType = vk::DescriptorType::eCombinedImageSampler,
            .pImageInfo = &set.infos[binding],
        };
    }
}

// Inside a rendering with WarpDepth's depth: the warp draws the frame it was left (g_window_push,
// g_window_shown) into area with passes.
void DrawWarp(vk::CommandBuffer cmd, const WarpPasses& passes, vk::Rect2D area) {
    const auto& dl = g_device->dispatch;
    constexpr auto Graphics = vk::PipelineBindPoint::eGraphics;
    const Pipeline& pass = passes.world;
    g_window_push.window_offset = {area.offset.x, area.offset.y};
    cmd.bindPipeline(Graphics, pass.pipeline, dl);
    cmd.bindDescriptorSets(Graphics, pass.layout, 0, g_warp_set, {}, dl);
    cmd.pushConstants(pass.layout, vk::ShaderStageFlagBits::eAllGraphics, 0, sizeof(g_window_push),
                      &g_window_push, dl);
    ShownSet shown;
    FillShown(shown);
    cmd.pushDescriptorSetKHR(Graphics, pass.layout, 1, shown.writes, dl);
    // Each draw lies at one depth, the second behind the first and before the cleared depth.
    vk::Viewport viewport{
        .x = static_cast<float>(area.offset.x),
        .y = static_cast<float>(area.offset.y),
        .width = static_cast<float>(area.extent.width),
        .height = static_cast<float>(area.extent.height),
        .minDepth = 1.0f,
        .maxDepth = 1.0f,
    };
    cmd.setViewport(0, viewport, dl);
    cmd.setScissor(0, area, dl);
    cmd.draw(3, 1, 0, 0, dl);
    viewport.minDepth = 0.5f;
    viewport.maxDepth = 0.5f;
    cmd.setViewport(0, viewport, dl);
    // The sets and the constants stay: the layouts are the same.
    cmd.bindPipeline(Graphics, passes.rest.pipeline, dl);
    cmd.draw(3, 1, 0, 0, dl);
}

// Motion Warp's passes for the frame: the last one, the warp itself, draws the generated picture,
// or with g_to_window set is left to the window's pass (DrawWindow).
void RecordWarp(vk::CommandBuffer cmd, vk::ImageView shown, bool characters, bool sprites,
                bool behind) {
    const auto& dl = g_device->dispatch;
    constexpr auto Compute = vk::PipelineStageFlagBits2::eComputeShader;
    constexpr auto Fragment = vk::PipelineStageFlagBits2::eFragmentShader;
    // The stages that read what the warp does: its pass before it, and its pixel program.
    constexpr vk::PipelineStageFlags2 warp_reads = Compute | Fragment;
    constexpr auto General = vk::ImageLayout::eGeneral;
    const auto groups = [](vk::Extent2D extent, u32 pixels = WideGroupPixels) {
        return std::array{(extent.width + pixels - 1) / pixels,
                          (extent.height + pixels - 1) / pixels};
    };
    constexpr auto Clear = vk::PipelineStageFlagBits2::eClear;
    constexpr vk::ImageSubresourceRange ColorRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    // Without this frame's sprites drawn into it, the nearest surfaces' pass reads none of the
    // sprites' image, which only takes the layout the pass's set names.
    if (!sprites) {
        ImageBarrier(*g_device, cmd, g_sprites.image, vk::ImageLayout::eUndefined, General, Compute,
                     vk::AccessFlagBits2::eNone, Compute, vk::AccessFlagBits2::eShaderSampledRead);
    }
    // The frame's copy of the world behind the Character list and its outlines marked what the
    // list carries; without a copy the image holds nothing the warp reads.
    ImageBarrier(*g_device, cmd, g_carried.image, behind ? General : vk::ImageLayout::eUndefined,
                 General, vk::PipelineStageFlagBits2::eFragmentShader,
                 behind ? vk::AccessFlagBits2::eShaderStorageWrite : vk::AccessFlagBits2::eNone,
                 warp_reads,
                 vk::AccessFlagBits2::eShaderSampledRead | vk::AccessFlagBits2::eShaderStorageRead |
                     vk::AccessFlagBits2::eShaderStorageWrite);
    // The last frame's tiles pass and warp read the nearest surfaces.
    for (const vk::Image image :
         {g_near.image, g_tiles.image, g_tile_owns.image, g_tile_lists.image, g_cell_motions.image,
          g_list_motions.image, g_fronts.image, g_glow.image, g_marks.image, g_ground.image}) {
        ImageBarrier(*g_device, cmd, image, vk::ImageLayout::eUndefined, General, Compute,
                     vk::AccessFlagBits2::eNone, Compute, vk::AccessFlagBits2::eShaderStorageWrite);
    }
    // No surface has gone on to a tile yet.
    ImageBarrier(*g_device, cmd, g_votes.image, vk::ImageLayout::eUndefined, General, Compute,
                 vk::AccessFlagBits2::eNone, Clear, vk::AccessFlagBits2::eTransferWrite);
    cmd.clearColorImage(g_votes.image, General,
                        vk::ClearColorValue{.uint32 = std::array{0u, 0u, 0u, 0u}}, ColorRange, dl);
    ImageBarrier(*g_device, cmd, g_votes.image, General, General, Clear,
                 vk::AccessFlagBits2::eTransferWrite, Compute,
                 vk::AccessFlagBits2::eShaderStorageRead |
                     vk::AccessFlagBits2::eShaderStorageWrite);
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_near_pass.pipeline, dl);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, g_near_pass.layout, 0, g_near_set, {},
                           dl);
    // The frame's world, in the top left of the scene's images, takes the near image's top left.
    const std::array<u32, 2> near_constants = FrameNear(g_frame);
    const u32 block = near_constants[0];
    const vk::Extent2D near_frame{(g_frame.width + block - 1) / block,
                                  (g_frame.height + block - 1) / block};
    const std::array<s32, 2> frame{static_cast<s32>(g_frame.width),
                                   static_cast<s32>(g_frame.height)};
    const std::array<s32, 2> near_size{static_cast<s32>(near_frame.width),
                                       static_cast<s32>(near_frame.height)};
    const NearPush near_push{.constants = near_constants,
                             .frame = frame,
                             .measured = Velocity::CharacterMotion() ? 1u : 0u,
                             .fog_moves = Fog::Moves() ? 1u : 0u,
                             .sprites = sprites ? 1u : 0u,
                             .motion_filled = Velocity::MotionMarked() ? 0u : 1u,
                             .fog = g_packet_address + Scene::FogOffset,
                             .light = g_packet_address + Scene::LightOffset};
    cmd.pushConstants(g_near_pass.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(near_push),
                      &near_push, dl);
    const auto near_groups = groups(near_frame);
    cmd.dispatch(near_groups[0], near_groups[1], 1, dl);
    // The pass leaves each tile's nearest surface, and what the tile holds of the list, too.
    for (const vk::Image image : {g_near.image, g_tiles.image, g_tile_owns.image}) {
        ImageBarrier(*g_device, cmd, image, General, General, Compute,
                     vk::AccessFlagBits2::eShaderStorageWrite, warp_reads,
                     vk::AccessFlagBits2::eShaderSampledRead);
    }
    const auto tile_groups = groups({(near_frame.width + TileTexels - 1) / TileTexels,
                                     (near_frame.height + TileTexels - 1) / TileTexels},
                                    GroupPixels);
    // The passes from here to the warp run in steps: the passes of a step read nothing that
    // another of the step writes, and no barrier parts them, so that they run side by side.
    const vk::MemoryBarrier2 written{
        .srcStageMask = Compute,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageWrite,
        .dstStageMask = warp_reads,
        .dstAccessMask = vk::AccessFlagBits2::eShaderStorageRead |
                         vk::AccessFlagBits2::eShaderSampledRead |
                         vk::AccessFlagBits2::eShaderStorageWrite,
    };
    const auto end_step = [&] {
        cmd.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &written}, dl);
    };
    // What the frame's motion blur spread of the list and its lines into the ground beside them:
    // the pass runs twice, and its second run reads the first one's marks.
    const bool smears = characters && behind && g_blur_scale != 0.0f;
    const auto smear = [&](u32 second) {
        constexpr auto Sampled = vk::DescriptorType::eCombinedImageSampler;
        const std::array<vk::DescriptorImageInfo, 4> infos{{
            {.imageView = g_carried.view, .imageLayout = General},
            {.imageView = g_tile_lists.view, .imageLayout = General},
            {.imageView = g_carried.view, .imageLayout = General},
            {.imageView = MotionBlur::NeighborView(), .imageLayout = General},
        }};
        std::array<vk::WriteDescriptorSet, 4> writes{};
        for (u32 binding = 0; binding < writes.size(); binding++) {
            writes[binding] = {
                .dstBinding = binding,
                .descriptorCount = 1,
                .descriptorType = binding == 2 ? vk::DescriptorType::eStorageImage : Sampled,
                .pImageInfo = &infos[binding],
            };
        }
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_smear_pass.pipeline, dl);
        cmd.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, g_smear_pass.layout, 0, writes,
                                 dl);
        // An invocation marks 4 by 4 pixels.
        const auto frame_groups = groups({(g_frame.width + 3) / 4, (g_frame.height + 3) / 4});
        const SmearPush smear_push{
            .near_frame = near_size,
            .frame = frame,
            .picture = {static_cast<float>(g_picture.width), static_cast<float>(g_picture.height)},
            .low = g_blur_low ? 1u : 0u,
            .second = second,
        };
        cmd.pushConstants(g_smear_pass.layout, vk::ShaderStageFlagBits::eCompute, 0,
                          sizeof(smear_push), &smear_push, dl);
        cmd.dispatch(frame_groups[0], frame_groups[1], 1, dl);
    };
    // Each tile's nearest surface to the tiles it goes on to, then each tile's nearest of those.
    // The bloom's blur spreads the list's light 16 texels of the bloom each way, and its bright
    // pass half a texel more; a cell is 16 texels of the nearest surfaces. A cell more lets the
    // list go on that far.
    const u32 bloom_pixels =
        (33 * Look::BloomDivisor * g_frame.width + 2 * g_render.width - 1) / (2 * g_render.width);
    const FrontsPush fronts_push{
        .near_frame = near_size,
        .share = g_share * g_camera_steadiness,
        .list_reach = static_cast<s32>((bloom_pixels + 16 * block - 1) / (16 * block) + 1),
    };
    const auto front = [&](const Pipeline& pass) {
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute, pass.pipeline, dl);
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, pass.layout, 0, g_fronts_set, {},
                               dl);
        cmd.pushConstants(pass.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(fronts_push),
                          &fronts_push, dl);
        cmd.dispatch(tile_groups[0], tile_groups[1], 1, dl);
    };
    // A frame of another size than the picture spreads the Character list and its lines over the
    // picture's pixels (frame_generation_marks.comp).
    const bool marks = characters && behind && (g_frame != g_picture || Look::Resampled());
    const WarpPush push{.share = g_share * g_camera_steadiness,
                        .characters = characters && behind ? 1u : 0u,
                        .near_frame = near_size,
                        .frame = frame,
                        .behind = behind ? 1u : 0u,
                        .list_bloom = Look::ListBloomView() ? 1u : 0u,
                        .grade = g_grade_address,
                        .meter = Look::MeterAddress(),
                        .picture_lowest = g_picture_lowest,
                        .picture_highest = g_picture_highest,
                        .light = g_light_address,
                        .blur_scale = g_blur_scale,
                        .blur_low = g_blur_low ? 1u : 0u,
                        .inked = g_device->fragment_stores ? 1u : 0u,
                        .marked = marks ? 1u : 0u};
    // Where the list is around each tile, with the surfaces' votes; then the tiles' fronts with
    // the blur's first marks, and the blur's second marks.
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_tiles_pass.pipeline, dl);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, g_tiles_pass.layout, 0, g_tiles_set, {},
                           dl);
    cmd.pushConstants(g_tiles_pass.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(near_size),
                      &near_size, dl);
    cmd.dispatch(tile_groups[0], tile_groups[1], 1, dl);
    front(g_votes_pass);
    end_step();
    front(g_fronts_pass);
    if (smears) {
        smear(0);
    }
    end_step();
    if (smears) {
        smear(1);
        end_step();
    }
    if (marks) {
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_marks_pass.pipeline, dl);
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, g_marks_pass.layout, 0, g_marks_set,
                               {}, dl);
        const MarksPush marks_push{
            .near_frame = near_size, .frame = frame, .spread = Look::Resampled() ? 1u : 0u};
        cmd.pushConstants(g_marks_pass.layout, vk::ShaderStageFlagBits::eCompute, 0,
                          sizeof(marks_push), &marks_push, dl);
        const auto picture_groups = groups(g_picture);
        cmd.dispatch(picture_groups[0], picture_groups[1], 1, dl);
    }
    // The share of the bloom that is the Character list's, once for each texel of the near image,
    // beside the picture's marks: neither reads the other's.
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_glow_pass.pipeline, dl);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, g_glow_pass.layout, 0, g_warp_set, {},
                           dl);
    cmd.pushConstants(g_glow_pass.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push), &push,
                      dl);
    cmd.dispatch(near_groups[0], near_groups[1], 1, dl);
    g_window_push = push;
    g_window_shown = shown;
    // How the picture differs from the world behind the list on the ground of each cell around
    // it, then of the cells the list covers. The first reads the picture's marks where the frame
    // has them, and runs beside their pass and the bloom's share in a frame without.
    const bool grounds = push.characters != 0;
    const auto ground = [&](const Pipeline& pass) {
        ShownSet shown_set;
        FillShown(shown_set);
        // A group of threads takes 8 cells of a row.
        constexpr u32 CellTexels = GroundTiles * TileTexels;
        const std::array<u32, 2> cell_groups{
            ((near_frame.width + CellTexels - 1) / CellTexels + 7) / 8,
            (near_frame.height + CellTexels - 1) / CellTexels};
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute, pass.pipeline, dl);
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, pass.layout, 0, g_warp_set, {}, dl);
        cmd.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, pass.layout, 1, shown_set.writes,
                                 dl);
        cmd.pushConstants(pass.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push), &push,
                          dl);
        cmd.dispatch(cell_groups[0], cell_groups[1], 1, dl);
    };
    if (grounds && !marks) {
        ground(g_ground_pass);
    }
    end_step();
    if (grounds && marks) {
        ground(g_ground_pass);
        end_step();
    }
    if (grounds) {
        ground(g_ground_spread_pass);
        end_step();
    }
    if (g_to_window) {
        return;
    }
    // The last frame's present read the generated picture, and this frame's reads it.
    constexpr auto Output = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
    ImageBarrier(*g_device, cmd, g_output.image, vk::ImageLayout::eUndefined,
                 vk::ImageLayout::eColorAttachmentOptimal, Fragment, vk::AccessFlagBits2::eNone,
                 Output, vk::AccessFlagBits2::eColorAttachmentWrite);
    const vk::RenderingAttachmentInfo generated{
        .imageView = g_output.view,
        .imageLayout = vk::ImageLayout::eColorAttachmentOptimal,
        .loadOp = vk::AttachmentLoadOp::eDontCare,
        .storeOp = vk::AttachmentStoreOp::eStore,
    };
    const vk::RenderingAttachmentInfo depth = WarpDepth(cmd);
    cmd.beginRendering({.renderArea = {{0, 0}, g_picture},
                        .layerCount = 1,
                        .colorAttachmentCount = 1,
                        .pColorAttachments = &generated,
                        .pDepthAttachment = &depth},
                       dl);
    DrawWarp(cmd, g_warp_pass, {{0, 0}, g_picture});
    cmd.endRendering(dl);
    ImageBarrier(*g_device, cmd, g_output.image, vk::ImageLayout::eColorAttachmentOptimal,
                 vk::ImageLayout::eShaderReadOnlyOptimal, Output,
                 vk::AccessFlagBits2::eColorAttachmentWrite, Fragment,
                 vk::AccessFlagBits2::eShaderSampledRead);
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
    MakeWindowPass();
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
    g_smear_layout = nullptr;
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
    g_ground_pass = {};
    g_ground_spread_pass = {};
    g_marks_pass = {};
    g_smear_pass = {};
    g_warp_pass = {};
    g_window_pass = {};
    g_to_window = false;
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
        g_character_depth = character_depth;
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

vk::ImageView BeginHudless(vk::CommandBuffer cmd, vk::Extent2D extent) {
    if (!Made() || extent != g_picture) {
        return {};
    }
    // The last frame's interpolation or its characters read it.
    ImageBarrier(*g_device, cmd, g_hudless.image, vk::ImageLayout::eUndefined,
                 vk::ImageLayout::eColorAttachmentOptimal,
                 vk::PipelineStageFlagBits2::eComputeShader |
                     vk::PipelineStageFlagBits2::eFragmentShader,
                 vk::AccessFlagBits2::eNone, vk::PipelineStageFlagBits2::eColorAttachmentOutput,
                 vk::AccessFlagBits2::eColorAttachmentWrite);
    return g_hudless.view;
}

void EndHudless(vk::CommandBuffer cmd) {
    ImageBarrier(
        *g_device, cmd, g_hudless.image, vk::ImageLayout::eColorAttachmentOptimal,
        vk::ImageLayout::eShaderReadOnlyOptimal, vk::PipelineStageFlagBits2::eColorAttachmentOutput,
        vk::AccessFlagBits2::eColorAttachmentWrite,
        vk::PipelineStageFlagBits2::eComputeShader | vk::PipelineStageFlagBits2::eFragmentShader,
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
    const u32 block = FrameNear(g_frame)[0];
    return SpriteMotionTarget{
        g_sprites.image,
        g_sprites.view,
        {(g_frame.width + block - 1) / block, (g_frame.height + block - 1) / block}};
}

bool CopiesBehind() {
    return g_warp && g_behind.image && Velocity::CharacterMotion();
}

void CopyBehind(vk::CommandBuffer cmd, vk::Image scene, vk::ImageView scene_view,
                vk::ImageView depth_view, vk::Extent2D extent, u64 packet_address, const u8* packet,
                Blur blur) {
    const auto& dl = g_device->dispatch;
    constexpr auto Output = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
    constexpr auto Compute = vk::PipelineStageFlagBits2::eComputeShader;
    constexpr auto Fragment = vk::PipelineStageFlagBits2::eFragmentShader;
    constexpr auto Attachment = vk::ImageLayout::eColorAttachmentOptimal;
    constexpr auto ReadOnly = vk::ImageLayout::eShaderReadOnlyOptimal;
    constexpr auto DepthReadOnly = vk::ImageLayout::eDepthStencilReadOnlyOptimal;
    constexpr auto General = vk::ImageLayout::eGeneral;
    constexpr auto Written = vk::AccessFlagBits2::eColorAttachmentWrite;
    constexpr auto Drawn =
        vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite;
    // The last frame's warp read the copy and what it carried, which keep nothing outside the
    // blocks copied.
    for (const vk::Image image : {g_behind.image, g_carried.image}) {
        ImageBarrier(*g_device, cmd, image, vk::ImageLayout::eUndefined, General, Compute,
                     vk::AccessFlagBits2::eNone, Compute, vk::AccessFlagBits2::eShaderStorageWrite);
    }
    ImageBarrier(*g_device, cmd, scene, Attachment, ReadOnly, Output, Written, Compute,
                 vk::AccessFlagBits2::eShaderSampledRead);
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, g_behind_pass.pipeline, dl);
    constexpr auto Sampled = vk::DescriptorType::eCombinedImageSampler;
    constexpr auto Storage = vk::DescriptorType::eStorageImage;
    const std::array<vk::DescriptorImageInfo, 8> infos{{
        {.imageView = scene_view, .imageLayout = ReadOnly},
        {.imageView = g_behind.view, .imageLayout = General},
        {.imageView = Velocity::CharacterBlocksView(), .imageLayout = General},
        {.imageView = depth_view, .imageLayout = DepthReadOnly},
        {.imageView = g_character_depth, .imageLayout = DepthReadOnly},
        {.imageView = Velocity::CharacterMotionView(), .imageLayout = ReadOnly},
        {.imageView = g_carried.view, .imageLayout = General},
        {.imageView = Fog::ScatteredView(), .imageLayout = General},
    }};
    constexpr std::array types{Sampled, Storage, Storage, Sampled,
                               Sampled, Sampled, Storage, Sampled};
    std::array<vk::WriteDescriptorSet, 8> writes{};
    for (u32 binding = 0; binding < writes.size(); binding++) {
        writes[binding] = {
            .dstBinding = binding,
            .descriptorCount = 1,
            .descriptorType = types[binding],
            .pImageInfo = &infos[binding],
        };
    }
    cmd.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, g_behind_pass.layout, 0, writes, dl);
    g_light_address = packet_address + Scene::LightOffset;
    Scene::MotionBlur motion_blur;
    std::memcpy(&motion_blur, packet + Scene::MotionBlurOffset, sizeof(motion_blur));
    g_blur_scale = blur == Blur::None ? 0.0f : motion_blur.velocity_scale;
    g_blur_low = blur == Blur::Low;
    constexpr u32 Block = Velocity::CharacterBlockPixels;
    // A pixel of the list is the nearest surface of a texel whose block lies within the near
    // pass's reach of it. The tiles around that texel's tile and the other tiles of their cells
    // lie less than 3 tiles from the texel.
    const std::array<u32, 2> near = FrameNear(extent);
    const u32 near_pixels = near[1] + near[0];
    const u32 tile_pixels = TileTexels * near[0];
    const u32 reach = near_pixels + 3 * tile_pixels + BehindPixels;
    const BehindPush push{
        .frame = {static_cast<s32>(extent.width), static_cast<s32>(extent.height)},
        .reach = static_cast<s32>((reach + Block - 1) / Block),
        .near_pixels = static_cast<s32>(near_pixels),
        .tile_pixels = static_cast<s32>(tile_pixels),
        .filter_pixels = static_cast<s32>(BehindPixels),
        .fogged = Fog::BehindReady() ? 1u : 0u,
        .light = g_light_address,
        .fog = packet_address + Scene::FogOffset,
    };
    cmd.pushConstants(g_behind_pass.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push),
                      &push, dl);
    cmd.dispatch((extent.width + Block - 1) / Block, (extent.height + Block - 1) / Block, 1, dl);
    ImageBarrier(*g_device, cmd, scene, ReadOnly, Attachment, Compute, vk::AccessFlagBits2::eNone,
                 Output, Drawn);
    // What the frame draws over its fog draws over the copy.
    ImageBarrier(*g_device, cmd, g_behind.image, General, Attachment, Compute,
                 vk::AccessFlagBits2::eShaderStorageWrite, Output, Drawn);
    // The outlines' lines add their marks.
    ImageBarrier(*g_device, cmd, g_carried.image, General, General, Compute,
                 vk::AccessFlagBits2::eShaderStorageWrite, Fragment,
                 vk::AccessFlagBits2::eShaderStorageRead |
                     vk::AccessFlagBits2::eShaderStorageWrite);
    g_behind_copied = true;
    g_grade_address = packet_address + Scene::GradeOffset;
    Scene::Grade grade;
    std::memcpy(&grade, packet + Scene::GradeOffset, sizeof(grade));
    SetPictureRange(grade);
}

vk::ImageView BehindView() {
    return g_behind.view;
}

void EndBehind(vk::CommandBuffer cmd) {
    // The warp reads the copy, and the bloom's bright pass of the world without the list.
    ImageBarrier(
        *g_device, cmd, g_behind.image, vk::ImageLayout::eColorAttachmentOptimal,
        vk::ImageLayout::eShaderReadOnlyOptimal, vk::PipelineStageFlagBits2::eColorAttachmentOutput,
        vk::AccessFlagBits2::eColorAttachmentWrite,
        vk::PipelineStageFlagBits2::eComputeShader | vk::PipelineStageFlagBits2::eFragmentShader,
        vk::AccessFlagBits2::eShaderSampledRead);
}

vk::ImageView CarriedView() {
    return g_behind_copied && g_device->fragment_stores ? g_carried.view : vk::ImageView{};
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
    // The last frame's warp read the characters' colour and depth.
    ImageBarrier(*g_device, cmd, g_drawn_colour.image, vk::ImageLayout::eUndefined,
                 vk::ImageLayout::eColorAttachmentOptimal, Fragment, vk::AccessFlagBits2::eNone,
                 Output, vk::AccessFlagBits2::eColorAttachmentWrite);
    ImageBarrier(*g_device, cmd, g_drawn.image, vk::ImageLayout::eUndefined,
                 vk::ImageLayout::eDepthStencilAttachmentOptimal, Fragment,
                 vk::AccessFlagBits2::eNone, Tests, DepthWrites, vk::ImageAspectFlagBits::eDepth);
    // The warp reads the colour only where the characters' depth holds one.
    const vk::RenderingAttachmentInfo colour{
        .imageView = g_drawn_colour.view,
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
    ImageBarrier(*g_device, cmd, g_drawn_colour.image, vk::ImageLayout::eColorAttachmentOptimal,
                 vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eColorAttachmentOutput,
                 vk::AccessFlagBits2::eColorAttachmentWrite,
                 vk::PipelineStageFlagBits2::eFragmentShader,
                 vk::AccessFlagBits2::eShaderStorageRead);
    ImageBarrier(*g_device, cmd, g_drawn.image, vk::ImageLayout::eDepthStencilAttachmentOptimal,
                 vk::ImageLayout::eShaderReadOnlyOptimal,
                 vk::PipelineStageFlagBits2::eLateFragmentTests,
                 vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
                 vk::PipelineStageFlagBits2::eFragmentShader,
                 vk::AccessFlagBits2::eShaderSampledRead, vk::ImageAspectFlagBits::eDepth);
}

void SetTimed(bool timed) {
    g_timed = timed;
}

void SetFrame(vk::Extent2D extent, u64 packet_address) {
    g_frame = extent;
    g_packet_address = packet_address;
}

bool Record(vk::CommandBuffer cmd, u64 frame, u64 completed, vk::Image depth, vk::Image motion,
            vk::Image picture, vk::ImageView picture_view, vk::Extent2D picture_extent, bool world,
            vk::Extent2D shown) {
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
    // The passes read the depth as a sampled image and the back buffer after the screen drawing;
    // the last frame's present read the output.
    if (world) {
        ImageBarrier(*g_device, cmd, depth, vk::ImageLayout::eDepthStencilReadOnlyOptimal,
                     vk::ImageLayout::eShaderReadOnlyOptimal,
                     vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                         vk::PipelineStageFlagBits2::eLateFragmentTests | Fragment,
                     vk::AccessFlagBits2::eNone, Compute | Fragment, Read, Depth);
    }
    ImageBarrier(*g_device, cmd, picture, vk::ImageLayout::eShaderReadOnlyOptimal,
                 vk::ImageLayout::eShaderReadOnlyOptimal,
                 vk::PipelineStageFlagBits2::eColorAttachmentOutput,
                 vk::AccessFlagBits2::eColorAttachmentWrite, Compute | Fragment, Read);
    // EndCharacters left the characters' colour in the general layout, which the warp's set names;
    // FSR 3.1 writes the generated picture as a compute shader's image.
    if (!characters) {
        ImageBarrier(*g_device, cmd, g_warp ? g_drawn_colour.image : g_output.image,
                     vk::ImageLayout::eUndefined, vk::ImageLayout::eGeneral, Fragment,
                     vk::AccessFlagBits2::eNone, g_warp ? Fragment : Compute,
                     g_warp ? vk::AccessFlagBits2::eShaderStorageRead
                            : vk::AccessFlagBits2::eShaderStorageWrite);
    }
    const vk::Image moved = world ? motion : g_still_motion.image;
    bool made = true;
    if (g_warp) {
        // A window that shows the picture pixel for pixel takes the warp as its own pass.
        g_to_window =
            g_window_pass.world.pipeline && g_window_pass.rest.pipeline && shown == g_picture;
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
    if (g_to_window) {
        g_window_depth = depth;
        g_window_picture = picture;
    } else {
        Release(cmd, world ? depth : vk::Image{}, picture, Compute | Fragment);
        // The warp left its picture for the present to read.
        if (!g_warp) {
            ImageBarrier(*g_device, cmd, g_output.image, vk::ImageLayout::eGeneral,
                         vk::ImageLayout::eShaderReadOnlyOptimal, Compute,
                         vk::AccessFlagBits2::eShaderStorageWrite, Fragment, Read);
        }
    }
    g_reset = !made;
    return made && !reset;
}

void SetWindow(vk::Format format, vk::Extent2D extent, Turn turn) {
    g_window_format = format;
    g_window_extent = extent;
    g_window_turn = turn;
    MakeWindowPass();
    if (g_warp && Made() && !MakeWarpDepth(g_picture)) {
        Free();
    }
}

bool DrawsWindow() {
    return g_to_window;
}

vk::RenderingAttachmentInfo BeginWindow(vk::CommandBuffer cmd) {
    return WarpDepth(cmd);
}

void DrawWindow(vk::CommandBuffer cmd, vk::Rect2D area) {
    g_window_push.contrast_saturation = Ui::WindowContrastSaturation();
    DrawWarp(cmd, g_window_pass, area);
}

void EndWindow(vk::CommandBuffer cmd) {
    if (!std::exchange(g_to_window, false)) {
        return;
    }
    Release(cmd, g_window_depth, g_window_picture, vk::PipelineStageFlagBits2::eFragmentShader);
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
