// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#ifdef SPEEDUPS
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_ballot : require
#endif

#include "scene.glsl"
#include "surface.glsl"

layout(set = 1, binding = 0) uniform sampler2D scene_depth;

layout(push_constant) uniform Constants {
    WorldDecals scene_decals;
    Light light;
};

layout(location = 0) flat in uint decal;
#ifdef SPEEDUPS
// The decal's record, as world_decal.vert says.
layout(location = 1) flat in vec4 view_to_decal_scale[4];
layout(location = 5) flat in vec4 world_view_material[3];
layout(location = 8) flat in vec4 color_scale;
layout(location = 9) flat in vec4 color_transform;
layout(location = 10) flat in vec4 normal_transform;
layout(location = 11) flat in vec4 parallax;
layout(location = 12) flat in uvec2 maps;
#endif

layout(location = 0) out vec4 g_albedo;
layout(location = 1) out vec4 g_normal;
layout(location = 2) out vec4 g_surface;

// The place in the view of the surface under the pixel, which has this depth.
vec3 Position(float depth) {
    const vec4 inverse_projection = light.inverse_projection;
    // Reverse depth to the game's OpenGL depth.
    const float distance_to_eye =
        1.0 / (inverse_projection.z * (1.0 - 2.0 * depth) + inverse_projection.w);
    // The upscaler's jitter moved the surface this depth belongs to by its offset.
    // The frame's size, in the top left of the images (DynamicResolution).
    const vec2 uv_on_screen =
        (gl_FragCoord.xy - vec2(light.jitter[0], light.jitter[1])) / light.scene_size;
    const vec2 ndc = vec2(2.0 * uv_on_screen.x - 1.0, 1.0 - 2.0 * uv_on_screen.y);
    return vec3(inverse_projection.xy * distance_to_eye * ndc, -distance_to_eye);
}

#ifdef SPEEDUPS
#define VIEW_TO_DECAL                                                                              \
    mat4x3(view_to_decal_scale[0].xyz, view_to_decal_scale[1].xyz, view_to_decal_scale[2].xyz,     \
           view_to_decal_scale[3].xyz)
#define NORMAL_SCALE                                                                               \
    vec3(view_to_decal_scale[0].w, view_to_decal_scale[1].w, view_to_decal_scale[2].w)
#define WORLD_VIEW                                                                                 \
    mat3(world_view_material[0].xyz, world_view_material[1].xyz, world_view_material[2].xyz)
#define MATERIAL                                                                                   \
    vec3(world_view_material[0].w, world_view_material[1].w, world_view_material[2].w)
#define COLOR_SCALE color_scale
#define COLOR_TRANSFORM color_transform
#define NORMAL_TRANSFORM normal_transform
#define PARALLAX parallax
#else
#define RECORD scene_decals.decals[decal]
#define VIEW_TO_DECAL mat4x3(RECORD.view_to_decal)
#define NORMAL_SCALE RECORD.normal_scale.xyz
#define WORLD_VIEW mat3(RECORD.world_view)
#define MATERIAL vec3(RECORD.roughness, RECORD.metallic, RECORD.translucency)
#define COLOR_SCALE RECORD.color_scale
#define COLOR_TRANSFORM RECORD.color_transform
#define NORMAL_TRANSFORM RECORD.normal_transform
#define PARALLAX RECORD.parallax
#endif

// The game's decal pixel program: the surface under the pixel, if the decal's box holds it, takes
// the decal's colour, normal and material, by the colour's alpha. maps: its textures' handles.
void Shade(float depth, vec3 position, uvec2 maps) {
    const mat4x3 view_to_decal = VIEW_TO_DECAL;
    const vec3 place = view_to_decal * vec4(position, 1.0);
    const vec4 normal_transform = NORMAL_TRANSFORM;
    const uint normal_map = maps.y;
    vec2 normal_uv = Transformed(normal_transform, place.xy);
    const vec2 dx = dFdx(normal_uv);
    const vec2 dy = dFdy(normal_uv);
    const vec4 parallax = PARALLAX;
    if (parallax.w > 0.0 && normal_map != 0u) {
        const vec3 view = normalize(position);
        const vec3 along = mat3(view_to_decal) * view;
        normal_uv = Parallax(normal_map, normal_uv, dx, dy, parallax.w * along.xy / -along.z,
                             dot(parallax.xyz, view));
    }
    const vec2 uv = (normal_uv - normal_transform.xy) / normal_transform.zw;
    const vec4 color = Sample(maps.x, Transformed(COLOR_TRANSFORM, uv)) * COLOR_SCALE;
    const vec3 tangent_normal =
        normal_map != 0u ? 2.0 * Sample(normal_map, normal_uv).rgb - 1.0 : vec3(0.0, 0.0, 1.0);
    // After the samples, whose derivatives need every pixel of their quad. The box holds x from 0
    // to 1, y from -1 to 0 and z from 0 to 1.
    if (depth <= 0.0 || any(greaterThan(abs(place - vec3(0.5, -0.5, 0.5)), vec3(0.5)))) {
        discard;
    }
    const vec3 n = normalize(-(WORLD_VIEW * (NORMAL_SCALE * tangent_normal)));
    g_albedo = color;
    g_normal = vec4(PackNormal(n), 0.0, color.a);
    g_surface = vec4(MATERIAL, color.a);
}

void main() {
    const float depth = texelFetch(scene_depth, ivec2(gl_FragCoord.xy), 0).r;
    const vec3 position = Position(depth);
#ifdef SPEEDUPS
    // A wave can hold the pixels of several decals. It shades one decal's pixels at a time, so its
    // textures' handles are the same in every lane, and a texture read needs no loop over the
    // lanes' handles. It takes at most one turn a lane: every turn ends at least its first lane.
    for (uint turn = 0u; turn < gl_SubgroupSize; turn++) {
        if (subgroupBroadcastFirst(decal) == decal) {
            Shade(depth, position, subgroupBroadcastFirst(maps));
            return;
        }
    }
#else
    Shade(depth, position, uvec2(RECORD.color_map, RECORD.normal_map));
#endif
}
