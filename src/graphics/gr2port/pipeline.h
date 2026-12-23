// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>
#include <span>
#include <string>
#include <vector>

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/window_turn.h"

namespace Gr2Port {

struct GraphicsPipelineInfo {
    std::span<const u32> vertex;
    /// None for no tessellation stages; with them, the topology is a list of patches of
    /// patch_control_points.
    std::span<const u32> tessellation_control;
    std::span<const u32> tessellation_evaluation;
    u32 patch_control_points = 0;
    /// None for no geometry stage.
    std::span<const u32> geometry;
    /// None for a depth-only pipeline.
    std::span<const u32> fragment;
    /// Undefined for no colour attachment. colors, when not empty, replaces it with several.
    vk::Format color = vk::Format::eUndefined;
    std::span<const vk::Format> colors;
    vk::Format depth = vk::Format::eUndefined;
    vk::PrimitiveTopology topology = vk::PrimitiveTopology::eTriangleList;
    vk::CullModeFlags cull = vk::CullModeFlagBits::eNone;
    bool depth_test = false;
    /// With depth_test, whether passing fragments write depth.
    bool depth_write = true;
    /// Greater for reverse depth, where nearer is greater.
    vk::CompareOp depth_compare = vk::CompareOp::eGreater;
    /// The depth bias is enabled and set as dynamic state.
    bool depth_bias = false;
    /// depth also holds stencil, whose reference is dynamic state: fragments that pass the depth
    /// test write the reference, or only fragments where the stencil equals it pass.
    bool stencil_replace = false;
    bool stencil_equal = false;
    /// depth also holds stencil, which the pipeline leaves alone.
    bool stencil_attachment = false;
    /// Colour blends over the target by the fragment's alpha.
    bool alpha_blend = false;
    /// The target keeps its alpha, with or without a blend.
    bool keep_target_alpha = false;
    /// Colour adds to the target scaled by one minus the fragment's alpha; the target keeps its
    /// alpha.
    bool premultiplied_blend = false;
    /// With a blend, every fragment sets the target's alpha to 0 instead.
    bool clear_target_alpha = false;
    /// Replaces the blend options above.
    const vk::PipelineColorBlendAttachmentState* blend = nullptr;
    /// The cull mode and the depth test and write are dynamic state.
    bool dynamic_depth_and_cull = false;
    /// The blend constants are dynamic state.
    bool dynamic_blend_constants = false;
    /// The primitive topology is dynamic state, of topology's class.
    bool dynamic_topology = false;
    /// The blend enable and equation are dynamic state; the device has dynamic_blend.
    bool dynamic_blend = false;
    /// How the target is turned from the picture, for programs that include window_turn.glsl.
    Turn turn = Turn::None;
    u32 push_constant_bytes = 0;
    /// The pipeline's descriptor sets, in set order.
    std::span<const vk::DescriptorSetLayout> set_layouts;
};

struct Pipeline {
    vk::Pipeline pipeline;
    vk::PipelineLayout layout;
};

/// A descriptor set layout of bindings.
vk::DescriptorSetLayout CreateSetLayout(const Device& device,
                                        std::span<const vk::DescriptorSetLayoutBinding> bindings);

/// A descriptor set layout of bindings whose descriptors are pushed with the commands.
vk::DescriptorSetLayout CreatePushSetLayout(
    const Device& device, std::span<const vk::DescriptorSetLayoutBinding> bindings);

/// A descriptor pool for sets sets with the descriptors of sizes.
vk::DescriptorPool CreateSetPool(const Device& device, u32 sets,
                                 std::span<const vk::DescriptorPoolSize> sizes);

/// A set of each of layouts from pool, in their order. Empty when the allocation fails.
std::vector<vk::DescriptorSet> AllocateSets(const Device& device, vk::DescriptorPool pool,
                                            std::span<const vk::DescriptorSetLayout> layouts);

/// The write of one image into a set's binding. info must live until the write is made.
vk::WriteDescriptorSet ImageWrite(vk::DescriptorSet set, u32 binding, vk::DescriptorType type,
                                  const vk::DescriptorImageInfo& info);

/// A sampler without mipmaps, clamped to the edge unless xy and z say otherwise.
vk::Sampler CreateSampler(const Device& device, vk::Filter filter,
                          vk::SamplerAddressMode xy = vk::SamplerAddressMode::eClampToEdge,
                          vk::SamplerAddressMode z = vk::SamplerAddressMode::eClampToEdge);

/// A pipeline for dynamic rendering with a dynamic viewport and scissor, no vertex input (the
/// shaders pull their data by device address) and push constants for every stage.
Pipeline CreateGraphicsPipeline(const Device& device, const GraphicsPipelineInfo& info);

/// A compute pipeline with push_constant_bytes of push constants and the given descriptor sets, its
/// specialization constants set by specialization when given.
Pipeline CreateComputePipeline(const Device& device, std::span<const u32> code,
                               u32 push_constant_bytes,
                               std::span<const vk::DescriptorSetLayout> set_layouts = {},
                               const vk::SpecializationInfo* specialization = nullptr);

/// A program's code, or with the experimental speedups (Settings::Speedups) its variant of them.
std::span<const u32> PickCode(std::span<const u32> code, std::span<const u32> speedups);

/// The SPIR-V code with its 32-bit specialization constant id set to value, as a specialization
/// sets it. Empty when the code has no such constant.
std::vector<u32> WithConstant(std::span<const u32> code, u32 id, u32 value);

/// The SPIR-V code with its boolean specialization constant id made true by default, or none
/// when the code has no such constant.
std::vector<u32> WithConstantTrue(std::span<const u32> code, u32 id);

/// A pixel program that includes helper_branches.glsl, with its EndHelperBranches made true on
/// AMD's proprietary driver; none when the code has no such constant there.
std::vector<u32> HelperBranchesEnded(const Device& device, std::span<const u32> code);

void DestroyPipeline(const Device& device, Pipeline& pipeline);

/// Makes pipelines on all the CPU's threads: Add copies a pipeline's states, and Build makes them
/// all. The shader code must live until Build returns.
class PipelineBatch {
public:
    explicit PipelineBatch(const Device& device);
    void Add(Pipeline& pipeline, const GraphicsPipelineInfo& info);
    void Add(Pipeline& pipeline, std::span<const u32> code, u32 push_constant_bytes,
             std::span<const vk::DescriptorSetLayout> set_layouts = {});
    /// Makes the pipelines noted since the last Build; true when every one of them was made.
    bool Build();

private:
    const Device& device;
    std::vector<std::function<void()>> builds;
    std::vector<Pipeline*> pipelines;
};

/// The stages of the pipeline the calling thread is building, each with its code's FNV-1a sum and
/// length, for the report of a fault; empty outside a build.
std::string PipelineBeingBuilt();

/// Names a pipeline of one stage that a thread makes by its own call, until the end of the scope,
/// as the two calls above name theirs.
class PipelineBuildNote {
public:
    PipelineBuildNote(const char* stage, std::span<const u32> code);
    ~PipelineBuildNote();
    PipelineBuildNote(const PipelineBuildNote&) = delete;
    PipelineBuildNote& operator=(const PipelineBuildNote&) = delete;
};

/// Runs build on a thread of its own, counted among the builds the game's start waits for.
void StartPipelineBuild(void (*build)());

/// Counts a build on one of the caller's threads among those the game's start waits for, until
/// PipelineBuildDone.
void PipelineBuildStarted();
void PipelineBuildDone();

/// Waits until every pipeline build started so far has returned, and logs their progress during a
/// long wait. True when it waited.
bool WaitForPipelineBuilds();

/// The builds the game's start waits for: the pipelines made by now, the number a start makes in
/// all, and whether a build is still running.
struct BuildProgress {
    u32 made = 0;
    u32 expected = 0;
    bool building = false;
};
BuildProgress PipelineBuildProgress();

/// A number for the extensions and features in info, which names the pipeline cache's file.
u64 DeviceSetup(const vk::DeviceCreateInfo& info);

/// Creates the device's pipeline cache from the file an earlier run saved for its setup.
void LoadPipelineCache(Device& device, u64 setup);

/// Any thread: writes the pipeline cache to its file when it holds pipelines the file does not.
/// While the start's builds run, the last of them saves.
void SavePipelineCache(const Device& device);

} // namespace Gr2Port
