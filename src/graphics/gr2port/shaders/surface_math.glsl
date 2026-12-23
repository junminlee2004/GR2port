// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The vector arithmetic of the game's surface pixel programs, in their order of operations.

#ifndef SURFACE_MATH_GLSL
#define SURFACE_MATH_GLSL

// The vector over its length.
vec3 Normalized(vec3 v) {
    return v * (1.0 / sqrt(v.z * v.z + (v.y * v.y + v.x * v.x)));
}

// The sign of the tangent's w as -1, 0 or 1.
float Handedness(float w) {
    return float((0.0 < w ? 1 : 0) - (0.0 > w ? 1 : 0));
}

// The normal crossed with the tangent: the bitangent before its sign.
vec3 Crossed(vec3 normal, vec3 tangent) {
    return vec3(tangent.y * -normal.z + normal.y * tangent.z,
                tangent.z * -normal.x + normal.z * tangent.x,
                tangent.x * -normal.y + normal.x * tangent.y);
}

float SmoothStep(float t) {
    return -2.0 * (t * (t * t)) + 3.0 * (t * t);
}

#endif
