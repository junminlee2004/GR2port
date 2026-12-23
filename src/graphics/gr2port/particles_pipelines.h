// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>

#include "graphics/gr2port/pipeline.h"
#include "graphics/gr2port/scene.h"

// The particle system's pipelines and what their programs take as push constants.
namespace Gr2Port::Particles {

inline constexpr u32 ProgramCount = static_cast<u32>(Scene::ParticleProgram::Count);
inline constexpr u32 ShapeCount = static_cast<u32>(Scene::ParticleShape::Count);
inline constexpr u32 FogFirstProgram = static_cast<u32>(Scene::ParticleProgram::Fog);
inline constexpr u32 FogEndProgram = static_cast<u32>(Scene::ParticleProgram::Distortion);
inline constexpr u32 OpaquePrograms = FogFirstProgram;
inline constexpr u32 SelfTranslucentPrograms = FogFirstProgram;
inline constexpr u32 ShadowPrograms = static_cast<u32>(Scene::ParticleShadowProgram::Count);

struct DrawPush {
    u64 draws;
    u64 particle;
    u64 emitter;
    u64 effect;
    u64 description;
    u64 material;
    u64 color;
    u64 light;
    u64 fog;
    u64 instance;
    u64 point_lights;
    u64 light_grid;
    u64 shadow_budget;
    u64 live_instances;
};

/// The G-buffer's debris programs' push constants: the draws', then the compaction's set-ups.
struct SurfacePush {
    DrawPush draw;
    u64 setups;
};

/// particle_compact.comp's push constants: the draws', then its jobs and the commands it writes.
struct CompactPush {
    DrawPush draw;
    u64 jobs;
    u64 commands;
};

/// particle_view.comp's: the draws', then its jobs and the areas it marks.
struct ViewPush {
    DrawPush draw;
    u64 jobs;
    u64 areas;
};

/// sprite_motion.vert's: the draws', then the last frame's emitters and the light's
/// view_to_previous.
struct SpriteMotionPush {
    DrawPush draw;
    u64 last_emitter;
    u64 view_to_previous;
};

/// gpu_particle_clear.comp's: the pool copy and its records.
struct ClearPush {
    u64 particles;
    u32 count;
    u32 padding;
};

struct UpdatePush {
    u64 emitter_in;
    u64 effect_in;
    u64 owner_in;
    u64 description;
    u64 emitter_out;
    u64 active;
};

struct StepPush {
    u64 records;
    u32 count;
    float frames;
};

struct ActivePush {
    u64 owners;
    u64 emitters;
    u64 descriptions;
    u64 steps;
    u64 active;
    u32 objects;
    u32 padding;
};

struct MovePush {
    u64 particle_in;
    u64 emitter_in;
    u64 effect_in;
    u64 description;
    u64 particle_out;
    u64 per_scene;
    u64 noise;
    u64 path_in;
    u64 path_out;
    u32 count;
    u32 padding;
};

struct SpawnPush {
    u64 effect_in;
    u64 description;
    u64 particle_out;
    u64 emitter_out;
    u64 active;
};

struct EmitterColorPush {
    u64 emitter_in;
    u64 description;
    u64 color_out;
    u64 per_scene;
    u64 active;
};

/// emitter_color.comp with PROBE.
struct ColorProbePush {
    EmitterColorPush colors;
    u64 dispatch;
    u32 groups[2];
};

/// The programs without a skin read the members before weights.
struct SamplePush {
    u64 vertices;
    u64 description;
    u64 particle_out;
    u64 emitter_out;
    u64 constants;
    u64 weights;
    u64 palette;
};

/// particle_half's push constants: the pass, its areas, the last texel of the frame in its source
/// (Dynamic Resolution draws into the top left), its target's size, and the areas' reach, 0 for
/// all.
struct HalfPush {
    u32 pass;
    u32 areas;
    std::array<s32, 2> last;
    std::array<s32, 2> size;
    u64 reach;
};

/// particle_list.comp's.
struct ListPush {
    u64 runs;
    u64 commands;
    u64 listed;
    u64 list;
};

/// particle_merge.comp's.
struct MergePush {
    u64 runs;
    u64 commands;
    u64 merged;
    u64 taken;
    u64 live;
    u64 indices;
    u64 mesh_indices;
    u32 slot_start;
    u32 index_room;
    u32 slot_room;
};

/// What the pipelines depend on.
struct PipelineInputs {
    vk::Format scene_format;
    vk::Format depth_format;
    /// Whether the half target's pipelines are made, for half_resolution_particles.
    bool half;
    vk::DescriptorSetLayout compute_layout;
    vk::DescriptorSetLayout draw_layout;
    vk::DescriptorSetLayout backup_layout;
    vk::DescriptorSetLayout half_layout;
};

struct Pipelines {
    std::array<Pipeline, ShapeCount * ProgramCount> draws;
    /// Pass 1's materials turn blending off: they replace the colour and clear the antialias
    /// history's mark, with the programs before the fog's.
    std::array<Pipeline, ShapeCount * OpaquePrograms> opaque;
    /// Kind 4's effect meshes, blended as the other particles, and replacing the colour in pass 1.
    Pipeline effect;
    Pipeline effect_opaque;
    /// Motion Warp's sprites that move with their emitter.
    Pipeline sprite_motion;
    std::array<Pipeline, SelfTranslucentPrograms * 2> self_translucent;
    std::array<Pipeline, ShadowPrograms> shadows;
    std::array<Pipeline, Scene::ParticleSurfacePipelines> surfaces;
    Pipeline update;
    Pipeline active;
    Pipeline step;
    Pipeline clear;
    Pipeline move;
    Pipeline spawn;
    Pipeline sample;
    Pipeline sample_skinned;
    /// ExtractEmitterColor, which reads the quarter copy of the last frame's albedo; the probe
    /// that sizes the copy; and BackupColorBuffer, which makes it.
    Pipeline emitter_color;
    Pipeline color_probe;
    Pipeline color_backup;
    Pipeline collision_backup;
    /// The draws into the half target.
    std::array<Pipeline, ShapeCount * ProgramCount> half_draws;
    Pipeline half_effect;
    /// The particle_half program's passes.
    Pipeline half_downsample;
    Pipeline half_composite;
    Pipeline half_depth_merge;
    Pipeline compact;
    Pipeline merge;
    Pipeline view_sprites;
    Pipeline view_models;
    Pipeline list;
};

/// Makes the pipelines, some of whose shaders run to thousands of instructions. False when one
/// fails.
bool BuildPipelines(const Device& device, const PipelineInputs& inputs, Pipelines& pipelines);

} // namespace Gr2Port::Particles
