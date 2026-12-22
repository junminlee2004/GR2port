// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The GPU particle pixel programs' push constants, included before particle_pixel.glsl: the draws,
// then the particles, the emitters, the effects, the descriptions and the materials. Programs that
// define PARTICLE_PUSH_LIGHTS also take the colours, the light, the fog, the instances, the point
// lights, their grid, the shadow pass's budget record (shadow_budget.glsl) and the debris programs'
// shown instances; particle_compact.comp also defines PARTICLE_PUSH_COMPACTION, particle_view.comp
// PARTICLE_PUSH_VIEWS and sprite_motion.vert PARTICLE_PUSH_MOTION.

#include "address.glsl"

#define PARTICLE_GPU_PUSH
layout(push_constant) uniform Push {
    Address draws_address;
    Address particle_address;
    Address emitter_address;
    Address effect_address;
    Address description_address;
    Address material_address;
#ifndef PARTICLE_PUSH_LIGHTS
    // The light's constants, in their place, for the frame's size (frame_size.glsl).
    layout(offset = 56) Address light_address;
#endif
#ifdef PARTICLE_PUSH_LIGHTS
    Address color_address;
    Address light_address;
    Address fog_address;
    Address instance_address;
    Address point_lights_address;
    Address light_grid_address;
    Address shadow_budget_address;
    // The debris programs' shown instances (Particles' compaction): a word a draw, where its list
    // starts, then the lists. For the sprites' programs, their lists (particle_list.comp).
    Address live_instances_address;
#endif
#ifdef PARTICLE_PUSH_MOTION
    // The last frame's emitters and the light's view_to_previous (sprite_motion.vert). After
    // PARTICLE_PUSH_LIGHTS's.
    Address last_emitter_address;
    Address view_to_previous_address;
#endif
#ifdef PARTICLE_PUSH_SETUPS
    // The set-ups the compaction stored for the G-buffer's debris programs
    // (particle_merged_vertex.glsl's LoadDebrisVertex). After PARTICLE_PUSH_LIGHTS's.
    Address setups_address;
#endif
#ifdef PARTICLE_PUSH_COMPACTION
    // The compaction's jobs, then their commands, and the commands it writes.
    Address compaction_jobs_address;
    Address compacted_commands_address;
#endif
#ifdef PARTICLE_PUSH_VIEWS
    // particle_view.comp's jobs, and the areas it marks.
    Address view_jobs_address;
    Address areas_address;
#endif
};

#define POOL_DESCRIPTIONS description_address
#include "particle_pools.glsl"

// The material table (particles.cpp): the byte offset of each material's record in it, then the
// records, one of zeros for every material the game left zero.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer MaterialOffsets {
    uint offsets[];
};

// The record of material; past the table, that of the last material, which the readers take as 0.
Address MaterialRecord(uint material) {
    return AddressAt(material_address,
                     MaterialOffsets(material_address).offsets[min(material, MaterialCount - 1u)]);
}
