// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <chrono>
#include <span>
#include <vector>

#include "common/logging/log.h"
#include "graphics/gr2port/catcher_counts.h"
#include "graphics/gr2port/catcher_note.h"
#include "graphics/gr2port/frame_generation.h"
#include "graphics/gr2port/particles_pipelines.h"
#include "graphics/gr2port/self_translucent.h"
#include "graphics/gr2port/shaders/collision_backup_comp.h"
#include "graphics/gr2port/shaders/color_backup_comp.h"
#include "graphics/gr2port/shaders/emitter_color_comp.h"
#include "graphics/gr2port/shaders/emitter_color_probe_comp.h"
#include "graphics/gr2port/shaders/gpu_emitter_spawn_catcher_comp.h"
#include "graphics/gr2port/shaders/gpu_emitter_spawn_comp.h"
#include "graphics/gr2port/shaders/gpu_object_update_comp.h"
#include "graphics/gr2port/shaders/gpu_particle_clear_comp.h"
#include "graphics/gr2port/shaders/gpu_particle_move_comp.h"
#include "graphics/gr2port/shaders/gpu_sample_mesh_comp.h"
#include "graphics/gr2port/shaders/gpu_sample_skinned_mesh_comp.h"
#include "graphics/gr2port/shaders/model_blur_frag.h"
#include "graphics/gr2port/shaders/model_blur_soft_frag.h"
#include "graphics/gr2port/shaders/model_distortion_frag.h"
#include "graphics/gr2port/shaders/model_distortion_soft_frag.h"
#include "graphics/gr2port/shaders/model_fog_lit_f16_frag.h"
#include "graphics/gr2port/shaders/model_fog_lit_frag.h"
#include "graphics/gr2port/shaders/model_fog_lit_soft_f16_frag.h"
#include "graphics/gr2port/shaders/model_fog_lit_soft_frag.h"
#include "graphics/gr2port/shaders/model_fog_soft_f16_frag.h"
#include "graphics/gr2port/shaders/model_fog_soft_frag.h"
#include "graphics/gr2port/shaders/model_gbuffer_soft_frag.h"
#include "graphics/gr2port/shaders/model_lit_f16_frag.h"
#include "graphics/gr2port/shaders/model_lit_frag.h"
#include "graphics/gr2port/shaders/model_lit_soft_f16_frag.h"
#include "graphics/gr2port/shaders/model_lit_soft_frag.h"
#include "graphics/gr2port/shaders/model_plain_soft_f16_frag.h"
#include "graphics/gr2port/shaders/model_plain_soft_frag.h"
#include "graphics/gr2port/shaders/model_shadow_budget_vert.h"
#include "graphics/gr2port/shaders/model_shadow_vert.h"
#include "graphics/gr2port/shaders/model_vert.h"
#include "graphics/gr2port/shaders/particle_active_comp.h"
#include "graphics/gr2port/shaders/particle_area_vert.h"
#include "graphics/gr2port/shaders/particle_compact_comp.h"
#include "graphics/gr2port/shaders/particle_effect_frag.h"
#include "graphics/gr2port/shaders/particle_effect_shadow_budget_vert.h"
#include "graphics/gr2port/shaders/particle_effect_shadow_frag.h"
#include "graphics/gr2port/shaders/particle_effect_shadow_vert.h"
#include "graphics/gr2port/shaders/particle_effect_vert.h"
#include "graphics/gr2port/shaders/particle_gem_frag.h"
#include "graphics/gr2port/shaders/particle_gem_shadow_budget_vert.h"
#include "graphics/gr2port/shaders/particle_gem_shadow_vert.h"
#include "graphics/gr2port/shaders/particle_gem_vert.h"
#include "graphics/gr2port/shaders/particle_half_frag.h"
#include "graphics/gr2port/shaders/particle_half_merge_frag.h"
#include "graphics/gr2port/shaders/particle_list_comp.h"
#include "graphics/gr2port/shaders/particle_merge_comp.h"
#include "graphics/gr2port/shaders/particle_mesh_shadow_frag.h"
#include "graphics/gr2port/shaders/particle_step_comp.h"
#include "graphics/gr2port/shaders/particle_surface_color_frag.h"
#include "graphics/gr2port/shaders/particle_surface_color_vert.h"
#include "graphics/gr2port/shaders/particle_surface_frag.h"
#include "graphics/gr2port/shaders/particle_surface_shadow_budget_vert.h"
#include "graphics/gr2port/shaders/particle_surface_shadow_vert.h"
#include "graphics/gr2port/shaders/particle_surface_tangent_color_frag.h"
#include "graphics/gr2port/shaders/particle_surface_tangent_color_vert.h"
#include "graphics/gr2port/shaders/particle_surface_tangent_frag.h"
#include "graphics/gr2port/shaders/particle_surface_tangent_vert.h"
#include "graphics/gr2port/shaders/particle_surface_vert.h"
#include "graphics/gr2port/shaders/particle_view_models_comp.h"
#include "graphics/gr2port/shaders/particle_view_sprites_comp.h"
#include "graphics/gr2port/shaders/sprite_blur_frag.h"
#include "graphics/gr2port/shaders/sprite_blur_soft_frag.h"
#include "graphics/gr2port/shaders/sprite_distortion_frag.h"
#include "graphics/gr2port/shaders/sprite_distortion_soft_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_flat_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_flat_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_lit_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_lit_flat_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_lit_flat_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_lit_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_lit_soft_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_lit_soft_flat_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_lit_soft_flat_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_lit_soft_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_soft_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_soft_flat_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_soft_flat_frag.h"
#include "graphics/gr2port/shaders/sprite_fog_soft_frag.h"
#include "graphics/gr2port/shaders/sprite_gbuffer_frag.h"
#include "graphics/gr2port/shaders/sprite_gbuffer_soft_frag.h"
#include "graphics/gr2port/shaders/sprite_lit_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_lit_frag.h"
#include "graphics/gr2port/shaders/sprite_lit_soft_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_lit_soft_frag.h"
#include "graphics/gr2port/shaders/sprite_material_vert.h"
#include "graphics/gr2port/shaders/sprite_motion_frag.h"
#include "graphics/gr2port/shaders/sprite_motion_vert.h"
#include "graphics/gr2port/shaders/sprite_plain_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_plain_frag.h"
#include "graphics/gr2port/shaders/sprite_plain_soft_f16_frag.h"
#include "graphics/gr2port/shaders/sprite_plain_soft_frag.h"
#include "graphics/gr2port/shaders/sprite_ribbon_shadow_budget_vert.h"
#include "graphics/gr2port/shaders/sprite_ribbon_shadow_vert.h"
#include "graphics/gr2port/shaders/sprite_ribbon_vert.h"
#include "graphics/gr2port/shaders/sprite_shadow_budget_vert.h"
#include "graphics/gr2port/shaders/sprite_shadow_frag.h"
#include "graphics/gr2port/shaders/sprite_shadow_soft_frag.h"
#include "graphics/gr2port/shaders/sprite_shadow_vert.h"
#include "graphics/gr2port/shaders/sprite_vert.h"
#include "graphics/gr2port/shadows.h"
#include "graphics/gr2port/textures.h"
#include "graphics/gr2port/world.h"

namespace Gr2Port::Particles {

namespace {

using Programs = std::array<std::span<const u32>, ProgramCount>;

constexpr Programs SpritePixels{
    SPRITE_PLAIN_FRAG,           SPRITE_PLAIN_SOFT_FRAG,   SPRITE_LIT_FRAG,
    SPRITE_LIT_SOFT_FRAG,        SPRITE_FOG_FRAG,          SPRITE_FOG_SOFT_FRAG,
    SPRITE_FOG_LIT_FRAG,         SPRITE_FOG_LIT_SOFT_FRAG, SPRITE_DISTORTION_FRAG,
    SPRITE_DISTORTION_SOFT_FRAG, SPRITE_BLUR_FRAG,         SPRITE_BLUR_SOFT_FRAG,
};
constexpr Programs ModelPixels{
    SPRITE_PLAIN_FRAG,     MODEL_PLAIN_SOFT_FRAG,      MODEL_LIT_FRAG,     MODEL_LIT_SOFT_FRAG,
    SPRITE_FOG_FRAG,       MODEL_FOG_SOFT_FRAG,        MODEL_FOG_LIT_FRAG, MODEL_FOG_LIT_SOFT_FRAG,
    MODEL_DISTORTION_FRAG, MODEL_DISTORTION_SOFT_FRAG, MODEL_BLUR_FRAG,    MODEL_BLUR_SOFT_FRAG,
};

// The programs before the distortion's that keep their colours in 16-bit floats (f16.glsl).
using F16Programs = std::array<std::span<const u32>, FogEndProgram>;

constexpr F16Programs SpriteF16Pixels{
    SPRITE_PLAIN_F16_FRAG,    SPRITE_PLAIN_SOFT_F16_FRAG,   SPRITE_LIT_F16_FRAG,
    SPRITE_LIT_SOFT_F16_FRAG, SPRITE_FOG_F16_FRAG,          SPRITE_FOG_SOFT_F16_FRAG,
    SPRITE_FOG_LIT_F16_FRAG,  SPRITE_FOG_LIT_SOFT_F16_FRAG,
};
constexpr F16Programs ModelF16Pixels{
    SPRITE_PLAIN_F16_FRAG,   MODEL_PLAIN_SOFT_F16_FRAG,   MODEL_LIT_F16_FRAG,
    MODEL_LIT_SOFT_F16_FRAG, SPRITE_FOG_F16_FRAG,         MODEL_FOG_SOFT_F16_FRAG,
    MODEL_FOG_LIT_F16_FRAG,  MODEL_FOG_LIT_SOFT_F16_FRAG,
};

struct Shape {
    std::span<const u32> vertex;
    vk::PrimitiveTopology topology;
    const Programs& pixels;
    const F16Programs& f16_pixels;
};
constexpr std::array<Shape, ShapeCount> Shapes{{
    {SPRITE_VERT, vk::PrimitiveTopology::eTriangleStrip, SpritePixels, SpriteF16Pixels},
    {SPRITE_RIBBON_VERT, vk::PrimitiveTopology::eTriangleStrip, SpritePixels, SpriteF16Pixels},
    {MODEL_VERT, vk::PrimitiveTopology::eTriangleList, ModelPixels, ModelF16Pixels},
}};

constexpr vk::ColorComponentFlags AllComponents =
    vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
    vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;

void AddCompute(PipelineBatch& batch, const PipelineInputs& inputs, Pipelines& pipelines) {
    const std::array compute_sets{inputs.compute_layout};
    batch.Add(pipelines.update, GPU_OBJECT_UPDATE_COMP, sizeof(UpdatePush), compute_sets);
    batch.Add(pipelines.active, PARTICLE_ACTIVE_COMP, sizeof(ActivePush));
    // Set 1 holds the curves for the compute stage (particle_gpu_vertex.glsl).
    const std::array compact_sets{Textures::SetLayout(), inputs.compute_layout};
    batch.Add(pipelines.compact, PARTICLE_COMPACT_COMP, sizeof(CompactPush), compact_sets);
    batch.Add(pipelines.merge, PARTICLE_MERGE_COMP, sizeof(MergePush));
    batch.Add(pipelines.view_sprites, PARTICLE_VIEW_SPRITES_COMP, sizeof(ViewPush), compact_sets);
    batch.Add(pipelines.view_models, PARTICLE_VIEW_MODELS_COMP, sizeof(ViewPush), compact_sets);
    batch.Add(pipelines.list, PARTICLE_LIST_COMP, sizeof(ListPush));
    batch.Add(pipelines.step, PARTICLE_STEP_COMP, sizeof(StepPush));
    batch.Add(pipelines.clear, GPU_PARTICLE_CLEAR_COMP, sizeof(ClearPush));
    batch.Add(pipelines.move, GPU_PARTICLE_MOVE_COMP, sizeof(MovePush), compute_sets);
    // The catcher's build counts the spawns its limits cut.
    static_assert(sizeof(SpawnPush) <= Catcher::Counts::Offset);
    batch.Add(pipelines.spawn,
              Catcher::On ? std::span<const u32>{GPU_EMITTER_SPAWN_CATCHER_COMP}
                          : std::span<const u32>{GPU_EMITTER_SPAWN_COMP},
              Catcher::Counts::PushBytes(sizeof(SpawnPush)), compute_sets);
    batch.Add(pipelines.sample, GPU_SAMPLE_MESH_COMP, sizeof(SamplePush));
    batch.Add(pipelines.sample_skinned, GPU_SAMPLE_SKINNED_MESH_COMP, sizeof(SamplePush));
    batch.Add(pipelines.emitter_color, EMITTER_COLOR_COMP, sizeof(EmitterColorPush), compute_sets);
    batch.Add(pipelines.color_probe, EMITTER_COLOR_PROBE_COMP, sizeof(ColorProbePush),
              compute_sets);
    const std::array backup_sets{inputs.backup_layout};
    batch.Add(pipelines.color_backup, COLOR_BACKUP_COMP, 2 * sizeof(u64), backup_sets);
    batch.Add(pipelines.collision_backup, COLLISION_BACKUP_COMP, sizeof(u64), backup_sets);
}

// The draws over the scene and, with half_resolution_particles, over the half target.
void AddSceneDraws(PipelineBatch& batch, const Device& device, const PipelineInputs& inputs,
                   std::span<const vk::DescriptorSetLayout> draw_sets, Pipelines& pipelines) {
    // The half target's blend: colour as over the scene, and alpha, the share of the scene that
    // shows through, scaled by one minus the fragment's alpha.
    constexpr vk::PipelineColorBlendAttachmentState Over{
        .blendEnable = true,
        .srcColorBlendFactor = vk::BlendFactor::eOne,
        .dstColorBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha,
        .colorBlendOp = vk::BlendOp::eAdd,
        .srcAlphaBlendFactor = vk::BlendFactor::eZero,
        .dstAlphaBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha,
        .alphaBlendOp = vk::BlendOp::eAdd,
        .colorWriteMask = AllComponents,
    };
    // Pass 1's draws replace the colour. They draw into the half target as they are, since it has
    // the scene's format: they replace its colour and zero its alpha, so none of the scene shows
    // through.
    constexpr vk::PipelineColorBlendAttachmentState Replace{
        .blendEnable = true,
        .srcColorBlendFactor = vk::BlendFactor::eOne,
        .dstColorBlendFactor = vk::BlendFactor::eZero,
        .colorBlendOp = vk::BlendOp::eAdd,
        .srcAlphaBlendFactor = vk::BlendFactor::eZero,
        .dstAlphaBlendFactor = vk::BlendFactor::eZero,
        .alphaBlendOp = vk::BlendOp::eAdd,
        .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                          vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA,
    };
    // A fog sprite takes its material's values from the vertex program, once a corner. A ribbon
    // cannot: its place on its curves changes along it.
    const std::array<std::span<const u32>, FogEndProgram - FogFirstProgram> sprite_fog_flat{
        SPRITE_FOG_FLAT_FRAG, SPRITE_FOG_SOFT_FLAT_FRAG, SPRITE_FOG_LIT_FLAT_FRAG,
        SPRITE_FOG_LIT_SOFT_FLAT_FRAG};
    const std::array<std::span<const u32>, FogEndProgram - FogFirstProgram> sprite_fog_flat_f16{
        SPRITE_FOG_FLAT_F16_FRAG, SPRITE_FOG_SOFT_FLAT_F16_FRAG, SPRITE_FOG_LIT_FLAT_F16_FRAG,
        SPRITE_FOG_LIT_SOFT_FLAT_F16_FRAG};
    // Over the half target an Adreno 6xx draws the 16-bit programs, a fifth faster where they cover
    // much of it. By itself Turnip runs them 128 wide, slower than the 32-bit programs at 64.
    constexpr u32 F16Subgroup = 64;
    const bool f16 = device.driver_id == vk::DriverId::eMesaTurnip && device.subgroup_size_control;
    // Each draw blends over the scene; with inputs.half also over the half target; and, where
    // opaque is given, pass 1's pipeline replaces the colour. half_f16, when not empty, is the half
    // target's fragment program.
    const auto add_scene_draw = [&](GraphicsPipelineInfo info, std::span<const u32> half_f16,
                                    Pipeline& full, Pipeline& half, Pipeline* opaque) {
        batch.Add(full, info);
        if (inputs.half) {
            GraphicsPipelineInfo half_info = info;
            half_info.blend = &Over;
            if (!half_f16.empty()) {
                half_info.fragment = half_f16;
                half_info.fragment_subgroup = F16Subgroup;
            }
            batch.Add(half, half_info);
        }
        if (opaque != nullptr) {
            info.blend = &Replace;
            batch.Add(*opaque, info);
        }
    };
    GraphicsPipelineInfo info{
        .color = inputs.scene_format,
        .depth = inputs.depth_format,
        .depth_test = true,
        .depth_write = false,
        .depth_compare = vk::CompareOp::eGreaterOrEqual,
        .premultiplied_blend = true,
        .clear_target_alpha = true,
        .dynamic_depth_and_cull = true,
        .push_constant_bytes = sizeof(DrawPush),
        .set_layouts = draw_sets,
    };
    for (u32 shape = 0; shape < ShapeCount; shape++) {
        info.topology = Shapes[shape].topology;
        for (u32 program = 0; program < ProgramCount; program++) {
            const bool flat_material = shape == static_cast<u32>(Scene::ParticleShape::Sprite) &&
                                       program >= FogFirstProgram && program < FogEndProgram;
            info.vertex =
                flat_material ? std::span<const u32>{SPRITE_MATERIAL_VERT} : Shapes[shape].vertex;
            info.fragment = flat_material ? sprite_fog_flat[program - FogFirstProgram]
                                          : Shapes[shape].pixels[program];
            std::span<const u32> half_f16;
            if (f16 && program < FogEndProgram) {
                half_f16 = flat_material ? sprite_fog_flat_f16[program - FogFirstProgram]
                                         : Shapes[shape].f16_pixels[program];
            }
            const u32 index = shape * ProgramCount + program;
            add_scene_draw(info, half_f16, pipelines.draws[index], pipelines.half_draws[index],
                           program < OpaquePrograms
                               ? &pipelines.opaque[shape * OpaquePrograms + program]
                               : nullptr);
        }
    }
    // Kind 4's effect meshes.
    info.vertex = PARTICLE_EFFECT_VERT;
    info.fragment = PARTICLE_EFFECT_FRAG;
    info.topology = vk::PrimitiveTopology::eTriangleList;
    add_scene_draw(info, {}, pipelines.effect, pipelines.half_effect, &pipelines.effect_opaque);
}

// The passes that make the half target's depth and move the target into the scene.
void AddHalfPasses(PipelineBatch& batch, const PipelineInputs& inputs, Pipelines& pipelines) {
    // The scene takes the target's colour plus its own times the target's alpha, and its
    // alpha turns 0 as under any particle.
    constexpr vk::PipelineColorBlendAttachmentState Composite{
        .blendEnable = true,
        .srcColorBlendFactor = vk::BlendFactor::eOne,
        .dstColorBlendFactor = vk::BlendFactor::eSrcAlpha,
        .colorBlendOp = vk::BlendOp::eAdd,
        .srcAlphaBlendFactor = vk::BlendFactor::eZero,
        .dstAlphaBlendFactor = vk::BlendFactor::eZero,
        .alphaBlendOp = vk::BlendOp::eAdd,
        .colorWriteMask = AllComponents,
    };
    const std::array half_sets{inputs.half_layout};
    batch.Add(pipelines.half_downsample, {
                                             .vertex = PARTICLE_AREA_VERT,
                                             .fragment = PARTICLE_HALF_FRAG,
                                             .depth = inputs.depth_format,
                                             .topology = vk::PrimitiveTopology::eTriangleStrip,
                                             .depth_test = true,
                                             .depth_compare = vk::CompareOp::eAlways,
                                             .push_constant_bytes = sizeof(HalfPush),
                                             .set_layouts = half_sets,
                                         });
    batch.Add(pipelines.half_composite, {
                                            .vertex = PARTICLE_AREA_VERT,
                                            .fragment = PARTICLE_HALF_FRAG,
                                            .color = inputs.scene_format,
                                            .topology = vk::PrimitiveTopology::eTriangleStrip,
                                            .blend = &Composite,
                                            .push_constant_bytes = sizeof(HalfPush),
                                            .set_layouts = half_sets,
                                        });
    const std::array merge_sets{inputs.half_layout, inputs.half_layout};
    batch.Add(pipelines.half_depth_merge, {
                                              .vertex = PARTICLE_AREA_VERT,
                                              .fragment = PARTICLE_HALF_MERGE_FRAG,
                                              .depth = inputs.depth_format,
                                              .topology = vk::PrimitiveTopology::eTriangleStrip,
                                              .depth_test = true,
                                              .depth_compare = vk::CompareOp::eGreaterOrEqual,
                                              .push_constant_bytes = sizeof(HalfPush),
                                              .set_layouts = merge_sets,
                                          });
}

void AddSelfTranslucentAndMotion(PipelineBatch& batch,
                                 std::span<const vk::DescriptorSetLayout> draw_sets,
                                 Pipelines& pipelines) {
    batch.Add(pipelines.sprite_motion, {
                                           .vertex = SPRITE_MOTION_VERT,
                                           .fragment = SPRITE_MOTION_FRAG,
                                           .color = FrameGeneration::SpriteMotionFormat,
                                           .topology = vk::PrimitiveTopology::eTriangleStrip,
                                           .push_constant_bytes = sizeof(SpriteMotionPush),
                                           .set_layouts = draw_sets,
                                       });
    for (u32 program = 0; program < SelfTranslucentPrograms; program++) {
        for (u32 tested = 0; tested < 2; tested++) {
            batch.Add(pipelines.self_translucent[program * 2 + tested],
                      {
                          .vertex = SPRITE_VERT,
                          .fragment = SpritePixels[program],
                          .color = SelfTranslucent::ColorFormat,
                          .depth = SelfTranslucent::DepthFormat,
                          .topology = vk::PrimitiveTopology::eTriangleStrip,
                          .depth_test = tested != 0,
                          .depth_write = false,
                          .depth_compare = vk::CompareOp::eGreaterOrEqual,
                          .stencil_equal = true,
                          .premultiplied_blend = true,
                          .push_constant_bytes = sizeof(DrawPush),
                          .set_layouts = draw_sets,
                      });
        }
    }
}

void AddShadows(PipelineBatch& batch, const Device& device,
                std::span<const vk::DescriptorSetLayout> draw_sets, Pipelines& pipelines) {
    struct ProgramPair {
        std::span<const u32> vertex;
        std::span<const u32> fragment;
        vk::PrimitiveTopology topology;
    };
    // The shadow pass's programs, with its time budget where the GPU has one.
    const bool budgeted = Shadows::Budgeted(device);
    const auto vertex = [budgeted](std::span<const u32> plain, std::span<const u32> budget) {
        return budgeted ? budget : plain;
    };
    const std::span<const u32> sprite = vertex(SPRITE_SHADOW_VERT, SPRITE_SHADOW_BUDGET_VERT);
    const std::span<const u32> ribbon =
        vertex(SPRITE_RIBBON_SHADOW_VERT, SPRITE_RIBBON_SHADOW_BUDGET_VERT);
    const std::array<ProgramPair, ShadowPrograms> shadow_programs{{
        {sprite, SPRITE_SHADOW_FRAG, vk::PrimitiveTopology::eTriangleStrip},
        {sprite, SPRITE_SHADOW_SOFT_FRAG, vk::PrimitiveTopology::eTriangleStrip},
        {vertex(MODEL_SHADOW_VERT, MODEL_SHADOW_BUDGET_VERT),
         {},
         vk::PrimitiveTopology::eTriangleList},
        {ribbon, SPRITE_SHADOW_FRAG, vk::PrimitiveTopology::eTriangleStrip},
        {ribbon, SPRITE_SHADOW_SOFT_FRAG, vk::PrimitiveTopology::eTriangleStrip},
        {vertex(PARTICLE_SURFACE_SHADOW_VERT, PARTICLE_SURFACE_SHADOW_BUDGET_VERT),
         PARTICLE_MESH_SHADOW_FRAG, vk::PrimitiveTopology::eTriangleList},
        {vertex(PARTICLE_GEM_SHADOW_VERT, PARTICLE_GEM_SHADOW_BUDGET_VERT),
         PARTICLE_MESH_SHADOW_FRAG, vk::PrimitiveTopology::eTriangleList},
        {vertex(PARTICLE_EFFECT_SHADOW_VERT, PARTICLE_EFFECT_SHADOW_BUDGET_VERT),
         PARTICLE_EFFECT_SHADOW_FRAG, vk::PrimitiveTopology::eTriangleList},
    }};
    for (u32 i = 0; i < ShadowPrograms; i++) {
        batch.Add(pipelines.shadows[i], {
                                            .vertex = shadow_programs[i].vertex,
                                            .fragment = shadow_programs[i].fragment,
                                            .depth = Shadows::DepthFormat,
                                            .topology = shadow_programs[i].topology,
                                            .depth_test = true,
                                            .depth_compare = vk::CompareOp::eLessOrEqual,
                                            .depth_bias = true,
                                            .dynamic_depth_and_cull = true,
                                            .push_constant_bytes = sizeof(DrawPush),
                                            .set_layouts = draw_sets,
                                        });
    }
}

// The draws into the world's surfaces, the meshes' with the programs of surface_pixels and
// gem_pixels.
void AddSurfaces(PipelineBatch& batch, const PipelineInputs& inputs,
                 std::span<const vk::DescriptorSetLayout> draw_sets,
                 std::span<const std::vector<u32>> surface_pixels, std::span<const u32> gem_pixels,
                 Pipelines& pipelines) {
    GraphicsPipelineInfo surface{
        .colors = World::SurfaceFormats,
        .depth = inputs.depth_format,
        .depth_test = true,
        .depth_compare = vk::CompareOp::eGreaterOrEqual,
        .dynamic_depth_and_cull = true,
        .push_constant_bytes = sizeof(SurfacePush),
        .set_layouts = draw_sets,
    };
    const auto add_surface = [&](u32 index, std::span<const u32> vertex,
                                 std::span<const u32> fragment) {
        surface.vertex = vertex;
        surface.fragment = fragment;
        batch.Add(pipelines.surfaces[index], surface);
    };
    add_surface(0, PARTICLE_SURFACE_VERT, surface_pixels[0]);
    add_surface(1, PARTICLE_SURFACE_TANGENT_VERT, surface_pixels[1]);
    add_surface(2, PARTICLE_SURFACE_COLOR_VERT, surface_pixels[2]);
    add_surface(3, PARTICLE_SURFACE_TANGENT_COLOR_VERT, surface_pixels[3]);
    add_surface(Scene::ParticleSurfaceGem, PARTICLE_GEM_VERT, gem_pixels);
    // The shapes' G-buffer programs take the draws' push constants.
    surface.push_constant_bytes = sizeof(DrawPush);
    const std::array<std::span<const u32>, 2> sprite_gbuffer{SPRITE_GBUFFER_FRAG,
                                                             SPRITE_GBUFFER_SOFT_FRAG};
    const std::array<std::span<const u32>, 2> model_gbuffer{SPRITE_GBUFFER_FRAG,
                                                            MODEL_GBUFFER_SOFT_FRAG};
    for (u32 shape = 0; shape < ShapeCount; shape++) {
        const bool model = shape == static_cast<u32>(Scene::ParticleShape::Model);
        surface.topology = Shapes[shape].topology;
        for (u32 soft = 0; soft < 2; soft++) {
            add_surface(Scene::ParticleSurfaceVariants + shape * 2 + soft, Shapes[shape].vertex,
                        model ? model_gbuffer[soft] : sprite_gbuffer[soft]);
        }
    }
}

} // namespace

bool BuildPipelines(const Device& device, const PipelineInputs& inputs, Pipelines& pipelines) {
    const auto start = std::chrono::steady_clock::now();
    PipelineBatch batch{device};
    const std::array draw_sets{Textures::SetLayout(), inputs.draw_layout};
    AddCompute(batch, inputs, pipelines);
    AddSceneDraws(batch, device, inputs, draw_sets, pipelines);
    if (inputs.half) {
        AddHalfPasses(batch, inputs, pipelines);
    }
    AddSelfTranslucentAndMotion(batch, draw_sets, pipelines);
    AddShadows(batch, device, draw_sets, pipelines);
    // The batch reads these programs until it is built.
    const std::array<std::vector<u32>, Scene::ParticleSurfaceVariants> surface_pixels{
        HelperBranchesEnded(device, PARTICLE_SURFACE_FRAG),
        HelperBranchesEnded(device, PARTICLE_SURFACE_TANGENT_FRAG),
        HelperBranchesEnded(device, PARTICLE_SURFACE_COLOR_FRAG),
        HelperBranchesEnded(device, PARTICLE_SURFACE_TANGENT_COLOR_FRAG),
    };
    const std::vector<u32> gem_pixels = HelperBranchesEnded(device, PARTICLE_GEM_FRAG);
    if (std::ranges::any_of(surface_pixels, &std::vector<u32>::empty) || gem_pixels.empty()) {
        LOG_ERROR(Render_Vulkan, "GR2port particles: a surface program has no EndHelperBranches");
        return false;
    }
    AddSurfaces(batch, inputs, draw_sets, surface_pixels, gem_pixels, pipelines);
    const bool built = batch.Build();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - start)
                        .count();
    if (!built) {
        LOG_ERROR(Render_Vulkan, "GR2port particles: a pipeline failed, after {} ms", ms);
        return false;
    }
    LOG_INFO(Render_Vulkan, "GR2port particles: pipelines built in {} ms", ms);
    return true;
}

} // namespace Gr2Port::Particles
