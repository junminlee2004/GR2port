// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require

#include "scene.glsl"

layout(set = 0, binding = 1) uniform sampler2D scene_depth;

// The grade, for the frame's size.
layout(push_constant) uniform Constants {
    Grade grade;
};

layout(location = 0) in vec2 position;

// The game's bloom pass 0 (PS 0x1bb8334): the scene's depth at the bloom's size, which only the
// glow draws test against, 1e-4 farther, so that a glow passes on its own surface.
void main() {
    vec2 uv = 0.5 * position + 0.5;
    // A frame smaller than the scene's images (DynamicResolution) lies in their top left.
    const vec2 image = vec2(textureSize(scene_depth, 0));
    if (any(lessThan(grade.scene_size, image))) {
        uv = min(uv * grade.scene_size, grade.scene_size - 0.5) / image;
    }
    gl_FragDepth = max(texture(scene_depth, uv).r - 1e-4, 0.0);
}
