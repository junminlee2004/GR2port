// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's vertex constants as column-major 4x4 matrices, and their rows times a point or a
// direction in the order of operations of the game's programs.

#extension GL_EXT_buffer_reference : require
#include "address.glsl"

layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer VertexConstants {
    float constants[];
};

// Row `row` of the matrix at constant `first` times the point, with 1 as its fourth component.
float PointRow(VertexConstants constants, uint first, uint row, vec3 point) {
    const uint at = first + row;
    return constants.constants[at] * point.x +
           (constants.constants[at + 4u] * point.y +
            (constants.constants[at + 8u] * point.z + constants.constants[at + 12u]));
}

// Row `row` of the matrix's upper 3x3 times the direction.
float DirectionRow(VertexConstants constants, uint first, uint row, vec3 direction) {
    const uint at = first + row;
    return constants.constants[at] * direction.x +
           (constants.constants[at + 4u] * direction.y +
            constants.constants[at + 8u] * direction.z);
}

vec3 TransformPoint(VertexConstants constants, uint first, vec3 point) {
    return vec3(PointRow(constants, first, 0u, point), PointRow(constants, first, 1u, point),
                PointRow(constants, first, 2u, point));
}

vec4 TransformPoint4(VertexConstants constants, uint first, vec3 point) {
    return vec4(PointRow(constants, first, 0u, point), PointRow(constants, first, 1u, point),
                PointRow(constants, first, 2u, point), PointRow(constants, first, 3u, point));
}

vec3 TransformDirection(VertexConstants constants, uint first, vec3 direction) {
    return vec3(DirectionRow(constants, first, 0u, direction),
                DirectionRow(constants, first, 1u, direction),
                DirectionRow(constants, first, 2u, direction));
}

// The clip position through the matrix at constant `first`, OpenGL depth (-w near to w far) turned
// to reverse depth (1 near to 0 far).
vec4 ClipPosition(VertexConstants constants, uint first, vec3 point) {
    const vec4 clip = TransformPoint4(constants, first, point);
    return vec4(clip.xy, 0.5 * (clip.w - clip.z), clip.w);
}

// The vector over its length, in the order of operations of the game's programs.
vec3 UnitVector(vec3 v) {
    return (1.0 / sqrt(v.z * v.z + (v.y * v.y + v.x * v.x))) * v;
}
