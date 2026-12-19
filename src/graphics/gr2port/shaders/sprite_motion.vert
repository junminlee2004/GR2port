// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Motion Warp's sprites that move with their emitter: a GPU particle's sprite as sprite.vert draws
// it, for a sprite in its emitter's frame whose emitter moved since the last frame, with the
// motion of its centre: its place in the last frame's clip space less its place in this frame's,
// the centre turned, scaled and moved by the emitter's last place and turn and viewed through the
// light's view_to_previous. The last frame's emitters keep their records in the other copy of the
// pool; one of another owner, or of an owner that just took it, gives no motion. Other sprites are
// not drawn.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_PUSH_LIGHTS
#define PARTICLE_PUSH_MOTION
#include "particle_gpu_push.glsl"
#include "particle_gpu_vertex.glsl"
#include "particle_gpu_model_vertex.glsl"
#include "particle_gpu_surface_vertex.glsl"
#include "particle_gpu_sprite_vertex.glsl"

// Scene::Light's view_to_previous, by columns.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer ViewToPrevious {
    float values[16];
};

// The centre's motion, and the corner's sides (-1 or 1).
layout(location = 11) flat out vec2 moved;
layout(location = 12) out vec2 side;

// The emitter object's mark of an owner that just took it (gpu_object_update.comp).
const uint ChangedMark = 0x27bc86abu;

// A row of a view or projection matrix applied to p, with the row's translation.
float Row(vec4 row, vec3 p) {
    return fma(row.z, p.z, fma(row.y, p.y, fma(row.x, p.x, row.w)));
}

void main() {
    gl_Position = vec4(0.0);
    moved = vec2(0.0);
    const uint corner = uint(gl_VertexIndex);
    side = vec2((corner & 1u) != 0u ? 1.0 : -1.0, (corner & 2u) != 0u ? 1.0 : -1.0);
    // The sprite's emitter is looked at before the sprite: most emitters held still, and their
    // sprites skip ParticleSpriteVertex, which sets draw_index as this does.
    draw_index = uint(gl_BaseInstance) >> 20;
    const Address draw = AddressAt(draws_address, draw_index, ParticleDrawBytes);
    const uint particle = RecordWords(draw).words[80] + (uint(gl_InstanceIndex) & 0xfffffu);
    const uint emitter = ParticleWord(particle, 12u) & 0xffffffu;
    if (emitter == 0u) {
        return;
    }
    const uvec4 owner = uvec4(EmitterWord(emitter, 8u), EmitterWord(emitter, 9u),
                              EmitterWord(emitter, 14u), 0u);
    const uvec2 last_owner =
        uvec2(TableWord(last_emitter_address, emitter, PoolEmitters(), EmitterBytes, 8u),
              TableWord(last_emitter_address, emitter, PoolEmitters(), EmitterBytes, 9u));
    if (DescriptionWord(owner.x, 18u) != 1u || owner.y == 0u || owner.z == ChangedMark ||
        last_owner != owner.xy) {
        return;
    }
    const vec4 place = EmitterVector(emitter, 0u);
    const vec4 turn = EmitterVector(emitter, 4u);
    const vec4 last_place =
        TableVector(last_emitter_address, emitter, PoolEmitters(), EmitterBytes, 0u);
    const vec4 last_turn =
        TableVector(last_emitter_address, emitter, PoolEmitters(), EmitterBytes, 4u);
    const vec3 local = ParticleVector(particle, 0u).xyz;
    const vec3 now = fma(vec3(place.w), Turned(turn, local), place.xyz);
    const vec3 before = fma(vec3(last_place.w), Turned(last_turn, local), last_place.xyz);
    if (now == before) {
        return;
    }
    const vec4 view_x = uintBitsToFloat(RecordRow(draw).row);
    const vec4 view_y = uintBitsToFloat(RecordRow(AddressAt(draw, 16u)).row);
    const vec4 view_z = uintBitsToFloat(RecordRow(AddressAt(draw, 32u)).row);
    const vec4 clip_x = uintBitsToFloat(RecordRow(AddressAt(draw, 64u)).row);
    const vec4 clip_y = uintBitsToFloat(RecordRow(AddressAt(draw, 80u)).row);
    const vec4 clip_w = uintBitsToFloat(RecordRow(AddressAt(draw, 112u)).row);
    const vec3 now_view = vec3(Row(view_x, now), Row(view_y, now), Row(view_z, now));
    const vec3 before_view = vec3(Row(view_x, before), Row(view_y, before), Row(view_z, before));
    const vec3 now_clip = vec3(Row(clip_x, now_view), Row(clip_y, now_view), Row(clip_w, now_view));
    ViewToPrevious m = ViewToPrevious(view_to_previous_address);
    const mat4 view_to_previous =
        mat4(m.values[0], m.values[1], m.values[2], m.values[3], m.values[4], m.values[5],
             m.values[6], m.values[7], m.values[8], m.values[9], m.values[10], m.values[11],
             m.values[12], m.values[13], m.values[14], m.values[15]);
    const vec4 previous = view_to_previous * vec4(before_view, 1.0);
    if (!(now_clip.z > 0.0) || !(previous.w > 0.0)) {
        return;
    }
    const vec4 clip = ParticleSpriteVertex();
    if (!(clip.w > 0.0)) {
        return;
    }
    moved = previous.xy / previous.w - now_clip.xy / now_clip.z;
    gl_Position = vec4(clip.x, clip.y, 0.5 * (clip.w - clip.z), clip.w);
}
