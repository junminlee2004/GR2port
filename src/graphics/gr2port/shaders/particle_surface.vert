// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle vertex programs of a GPU particle's surface, 0x1b49bb4 and with VERTEX_COLOR,
// TANGENT or both 0x1b56a18, 0x1b4cfec and 0x1b59e88: the model's point as in model_shadow.vert,
// with the depth's sign turned in GR2port's clip z, its normal, its window's texture coordinates,
// the height fog's colour and the listed colour. VERTEX_COLOR multiplies the colour by the mesh's.
// TANGENT adds the mesh's tangent, turned as the normal is, and the parallax shift of the moved
// view position.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_PUSH_LIGHTS
#define PARTICLE_PUSH_SETUPS
#include "particle_gpu_push.glsl"
uint mesh_vertex;
#define MESH_VERTEX mesh_vertex
#include "effect_mesh.glsl"
#include "particle_gpu_vertex.glsl"
#include "particle_gpu_model_vertex.glsl"
#include "particle_gpu_surface_vertex.glsl"
#include "particle_merged_vertex.glsl"

// All 0 for particles not shown.
#ifdef TANGENT
// The tangent, and its w.
layout(location = 0) out vec4 out_tangent;
#define FIRST 1
#else
#define FIRST 0
#endif
// The texture coordinates, and with TANGENT the parallax shift in z and w.
layout(location = FIRST) out vec4 out_coordinates;
// The colour, and in w the vertex colour's alpha, 1 without VERTEX_COLOR.
layout(location = FIRST + 1) out vec4 out_color;
// The normal, and the fog's red in w.
layout(location = FIRST + 2) out vec4 out_normal;
// The fog's green and blue, and the colour's alpha in z.
layout(location = FIRST + 3) out vec4 out_fog;

void main() {
    const uint instance = DebrisInstance();
    gl_Position = vec4(0.0);
    const DebrisDraw draw = LoadDebrisDraw();
    if (IsNull(draw.vertices)) {
        return;
    }
    const DebrisVertex vertex = LoadDebrisVertex(draw, instance);
    const DebrisSurface surface = LoadDebrisSurface(vertex.setup.point);
    const ParticleModelPoint point = DebrisModelAt(draw, vertex.setup, vertex.position);
    const vec4 clip = DebrisModelClip(draw, point);
    gl_Position = vec4(clip.x, clip.y, 0.5 * (clip.w - clip.z), clip.w);
    const vec3 normal = DebrisNormal(draw, point, 2.0 * vertex.normal + -1.0);
#ifdef TANGENT
    const vec4 tangent = vec4(DebrisNormal(draw, point, vertex.tangent.xyz), vertex.tangent.w);
#endif
    const vec2 coordinates = DebrisCoordinates(point, surface, vertex.texcoord);
#ifdef TANGENT
    const vec2 parallax = ParallaxShift(DebrisMovedView(draw, point), normal, tangent);
#else
    const vec2 parallax = vec2(0.0);
#endif
    const vec3 fog = DebrisFog(draw, vertex.position.y);
#ifdef VERTEX_COLOR
    const vec4 own_color = vec4(vertex.color.rgb * point.color.rgb, point.color.a);
    const float vertex_alpha = vertex.color.a;
#else
    const vec4 own_color = point.color;
    const float vertex_alpha = 1.0;
#endif
    const vec4 color = DebrisListedColor(draw, surface.listed, own_color);
    out_fog = vec4(fog.y, fog.z, color.a, 0.0);
    out_normal = vec4(normal, fog.x);
    out_color = vec4(color.rgb, vertex_alpha);
    out_coordinates = vec4(coordinates, parallax);
#ifdef TANGENT
    out_tangent = tangent;
#endif
}
