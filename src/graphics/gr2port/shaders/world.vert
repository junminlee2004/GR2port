// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require

#include "merged_index.glsl"
#include "scene.glsl"
#include "vertex.glsl"

layout(push_constant) uniform Constants {
    Draws scene_draws;
    Materials scene_materials;
};

layout(location = 0) out vec3 normal;
// The tangent, and in w the sign of the bitangent.
layout(location = 1) out vec4 tangent;
// Texture coordinates, and in zw the parallax direction.
layout(location = 2) out vec4 texcoord;
layout(location = 3) out vec4 vertex_color;
layout(location = 4) out vec3 gradation;
// The draw's material, its flags, its texture and its record, then its colour scale, so that the
// pixel program need not wait for the record.
layout(location = 5) flat out uvec4 draw_words;
layout(location = 6) flat out vec4 draw_color_scale;

// The least distance of the eye from a surface's plane in the parallax direction, in metres.
// Closer, the game's 1 / dot grows without bound and smears the texture into slices.
const float ParallaxEyeDistance = 0.25;
// Keeps an absent normal or tangent, which is zero, at zero.
const float LeastSquare = 1e-30;

// The parallax direction of a vertex in its tangent plane.
vec2 ParallaxDirection(vec3 view_position, float bitangent_sign, uint flags) {
    const float inverse_distance = inversesqrt(dot(view_position, view_position));
    const vec3 eye = view_position * inverse_distance;
    // The eye counts as at least ParallaxEyeDistance from the surface's plane, and in front of it
    // where the draw culls back faces.
    const float least = ParallaxEyeDistance * inverse_distance;
    const float cosine = dot(normal, eye);
    const float facing = 1.0 / ((flags & MaterialTwoSided) != 0u && cosine > 0.0
                                    ? max(cosine, least)
                                    : min(cosine, -least));
    return 0.1 * facing *
           vec2(dot(tangent.xyz, eye), bitangent_sign * dot(eye, cross(normal, tangent.xyz)));
}

// The game's G2_BG_Main vertex programs without their velocity: the view-space frame, the parallax
// direction in the frame's tangent plane, and the colour the model's height blends to.
void main() {
    const uint record = DRAW_RECORD;
    Draws draw = DrawAt(scene_draws, record);
    // What every draw reads of its record loads before the first test, so that it waits for the
    // record once.
    const Address vertices = draw.draws[0].vertices;
    const uint stride_bits = draw.draws[0].stride;
    const uint bones = draw.draws[0].bones;
    const uint material = draw.draws[0].material;
    const uint flags = draw.draws[0].material_flags;
    const mat4 world_view = draw.draws[0].world_view;
    const mat4 world_view_projection = draw.draws[0].world_view_projection;
    draw_words = uvec4(material, flags, draw.draws[0].texture, record);
    draw_color_scale = draw.draws[0].color_scale;
    // A blanked record draws nothing.
    if (IsNull(vertices)) {
        gl_Position = vec4(0.0);
        return;
    }
    WholeVertex vertex;
    if ((stride_bits & WholeVertexStride) != 0u) {
        vertex = LoadWholeVertex(vertices, stride_bits);
    } else {
        const uint normal_element = draw.draws[0].normal;
        const uint tangent_element = draw.draws[0].tangent;
        const uint color_element = draw.draws[0].vertex_color;
        vertex.position = LoadPosition(vertices, stride_bits, draw.draws[0].position);
        vertex.texcoord = LoadTexcoord(vertices, stride_bits, draw.draws[0].texcoord);
        vertex.normal = (normal_element >> 8) != 0u
                            ? LoadNormal(vertices, stride_bits, normal_element)
                            : vec3(0.0);
        vertex.tangent = (normal_element >> 8) != 0u && (tangent_element >> 8) != 0u
                             ? LoadTangent(vertices, stride_bits, tangent_element)
                             : vec4(0.0);
        vertex.color = (color_element >> 8) != 0u
                           ? LoadVertexColor(vertices, stride_bits, color_element)
                           : vec4(1.0);
    }
    vec3 model = vertex.position;
    if (bones != 0u) {
        const Address skin = draw.draws[0].skin;
        const Address palette = draw.draws[0].palette;
        if (IsNull(skin) || IsNull(palette)) {
            gl_Position = vec4(0.0);
            return;
        }
        // The position, the normal and the tangent take one blend of the bones.
        const BlendedBones blended = BlendBones(skin, palette, bones);
        model = Skinned(blended, vertex.position);
        vertex.normal = Turned(blended, vertex.normal);
        vertex.tangent.xyz = Turned(blended, vertex.tangent.xyz);
    }
    const vec3 view_position = (world_view * vec4(model, 1.0)).xyz;
    // The record's matrix puts the reversed depth, 1 near to 0 far, in z.
    gl_Position = world_view_projection * vec4(model, 1.0);

    texcoord = vec4(vertex.texcoord, 0.0, 0.0);
    if (material == 0u) {
        const vec4 transform = draw.draws[0].texcoord_transform;
        texcoord.xy = transform.xy + transform.zw * vertex.texcoord;
    }
    const vec3 view_normal = mat3(world_view) * vertex.normal;
    normal = view_normal * inversesqrt(max(dot(view_normal, view_normal), LeastSquare));
    const vec3 view_tangent = mat3(world_view) * vertex.tangent.xyz;
    tangent = vec4(view_tangent * inversesqrt(max(dot(view_tangent, view_tangent), LeastSquare)),
                   vertex.tangent.w);
    if ((flags & MaterialParallax) != 0u) {
        texcoord.zw = ParallaxDirection(view_position, vertex.tangent.w, flags);
    }
    vertex_color = vertex.color;
    gradation = vec3(1.0);
    // The pixels of a material with one of these flags read the gradation.
    if ((flags & (MaterialGradation | MaterialGem | MaterialRooms)) != 0u) {
        Materials table = scene_materials;
        const vec4 low = table.materials[material - 1u].gradation_low;
        const vec4 high = table.materials[material - 1u].gradation_high;
        gradation =
            mix(low.rgb, high.rgb, clamp(high.w * (vertex.position.y - low.w), 0.0, 1.0));
        // A gem has no gradation: its pixels refract the view ray instead.
        if ((flags & MaterialGem) != 0u) {
            gradation = view_position;
        }
        // Nor do rooms: they take the position and normal in the model's space.
        if ((flags & MaterialRooms) != 0u) {
            gradation = model;
            vertex_color = vec4(vertex.normal, 0.0);
        }
    }
}
