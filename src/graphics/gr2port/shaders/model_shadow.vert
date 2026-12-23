// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle vertex program 0x1b659e0, a GPU particle's model in the shadow pass: the mesh
// point as ParticleModel places it, 0 for a particle not shown. With SURFACE 0x1b50b74, a GPU
// particle's surface: the particle is picked through the instance list where c_materialAttr.w
// reaches 1 - 2^-23.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_PUSH_LIGHTS
#include "particle_gpu_push.glsl"
uint mesh_vertex;
#define MESH_VERTEX mesh_vertex
#include "effect_mesh.glsl"
#include "particle_gpu_vertex.glsl"
#include "particle_gpu_model_vertex.glsl"
#include "particle_merged_vertex.glsl"
#include "shadow_budget.glsl"

// The particle's colour, and with SURFACE only its alpha in x.
layout(location = 0) out vec4 attr0;

void main() {
    const uint instance = DebrisInstance();
    gl_Position = vec4(0.0);
    EffectMesh mesh = EffectMesh(AddressAt(draws_address, draw_index, ParticleDrawBytes, 384u));
    if (IsNull(mesh.vertices)) {
        return;
    }
    const vec3 mesh_position = MeshPosition(mesh);
    uint particle = DrawWords().words[80] + instance;
#ifdef SURFACE
    if (DrawFloat(75u) >= uintBitsToFloat(0x3f7ffffeu)) {
        // The list holds a word a particle of the pool; past it, particle 0.
        particle = TableWord(instance_address, particle, PoolParticles(), 4u, 0u);
    }
#endif
    const ParticleModelPoint point = ParticleModel(particle, instance, mesh_position);
    gl_Position = ShadowBudgeted(VulkanClip(ModelClip(point)), shadow_budget_address);
#ifdef SURFACE
    attr0 = vec4(point.color.a, 0.0, 0.0, 0.0);
#else
    attr0 = point.color;
#endif
}
