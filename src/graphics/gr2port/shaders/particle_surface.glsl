// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the game's mesh particle surface programs share beside particle_material.glsl.

#ifndef PARTICLE_SURFACE_GLSL
#define PARTICLE_SURFACE_GLSL

#include "particle_material.glsl"

// The surface material's pixel constants (WriteSurfaceMaterial): ColorScale, the punch-through
// threshold, each map's offset and repeat, and the surface values with the emissive.
const uint ColorScale = 0u;
const uint PunchThrough = 3u;
const uint ColorTransform = 8u;
const uint NormalTransform = 16u;
const uint MaskTransform = 24u;
const int Values = 29;
const uint MaskMap = 2u;

#include "game_math.glsl"

// A map's place: its repeat times the mesh's coordinates, plus its offset. The programs clear the
// lowest bit of the x.
vec2 MapPlace(ParticleMaterial material, uint transform, vec2 mesh_place) {
    return vec2(LowBitCleared(material.pixel_constants[transform + 2u] * mesh_place.x +
                              material.pixel_constants[transform]),
                material.pixel_constants[transform + 3u] * mesh_place.y +
                    material.pixel_constants[transform + 1u]);
}

// The normal map's place: its repeat times the mesh's texture coordinates, plus its offset.
vec2 NormalPlace(ParticleMaterial material, vec2 texcoord) {
    return vec2(material.pixel_constants[NormalTransform + 2u] * texcoord.x +
                    material.pixel_constants[NormalTransform],
                material.pixel_constants[NormalTransform + 3u] * texcoord.y +
                    material.pixel_constants[NormalTransform + 1u]);
}

// The mesh's texture coordinates at a place of the normal map: NormalPlace turned back.
vec2 MeshPlaceAt(ParticleMaterial material, vec2 normal_place) {
    const vec2 offset = vec2(material.pixel_constants[NormalTransform],
                             material.pixel_constants[NormalTransform + 1u]);
    const vec2 repeat = vec2(material.pixel_constants[NormalTransform + 2u],
                             material.pixel_constants[NormalTransform + 3u]);
    const vec2 inverse = vec2(1.0 / repeat.x, 1.0 / repeat.y);
    return vec2(-offset.x * inverse.x + inverse.x * normal_place.x,
                -offset.y * inverse.y + inverse.y * normal_place.y);
}

// A colour channel's overlay with the layer value, in the order of operations of the game's
// programs.
float Overlay(float base, float layer) {
    const bool bright = 0.5 <= base;
    const float flip = bright ? -1.0 : 0.0;
    const float product = layer * base;
    float overlay = 2.0 * product + (bright ? 1.0 : 0.0);
    overlay = 2.0 * product * flip + overlay;
    return (-2.0 * ((1.0 - layer) * base) + fma(-layer, 2.0, 2.0)) * flip + overlay;
}

// A colour channel, factor times other, halfway to its overlay with the layer value.
float HalfOverlay(float factor, float other, float layer) {
    const float base = factor * other;
    const float difference = factor * -other + Overlay(base, layer);
    return 0.5 * difference + base;
}

// The G-buffer's normal: x and y over their length, times sqrt(0.5 z + 0.5) of the normal with z
// turned.
vec2 PackNormal(vec3 normal) {
    const float inverse =
        1.0 / sqrt(normal.z * normal.z + (normal.y * normal.y + normal.x * normal.x));
    const float x = inverse * normal.x;
    const float y = inverse * normal.y;
    const float z = -inverse * normal.z;
    const float xy2 = max(uintBitsToFloat(0x358637bdu), y * y + x * x);
    const float scale = 1.0 / sqrt(xy2) * sqrt(abs(0.5 * z + 0.5));
    return vec2(scale * x, scale * y);
}

layout(location = 0) out vec4 color0;
layout(location = 1) out vec4 color1;
layout(location = 2) out vec4 color2;

// The G-buffer's colour, normal and surface values, as halves.
void WriteSurface(vec3 color, vec2 packed_normal, vec4 values) {
    color0 = vec4(unpackHalf2x16(packHalf2x16(vec2(color.r, color.g))),
                  unpackHalf2x16(packHalf2x16(vec2(color.b, 1.0))));
    color1 = vec4(unpackHalf2x16(packHalf2x16(packed_normal)), 0.0, 0.0);
    color2 = vec4(unpackHalf2x16(packHalf2x16(values.xy)),
                  unpackHalf2x16(packHalf2x16(values.zw)));
}

#endif
