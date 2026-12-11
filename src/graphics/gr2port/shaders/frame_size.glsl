// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The frame's size and the scene images', which the renderer writes after the particles' light
// constants (Scene::ParticleFrameSizeOffset), for the programs that read those constants: Dynamic
// Resolution draws a frame into the top left of the images. Needs address.glsl.

#ifndef FRAME_SIZE_GLSL
#define FRAME_SIZE_GLSL

#extension GL_EXT_buffer_reference : require

#include "frame_texel.glsl"

layout(buffer_reference, std430, buffer_reference_align = 8) readonly buffer FrameSizes {
    vec2 frame;
    vec2 images;
};
const uint FrameSizesOffset = 240u;

// The frame's size in a target of target texels: the scene's images, or with
// half_resolution_particles half of them, rounded up.
vec2 FrameTarget(Address light_constants, vec2 target) {
    FrameSizes sizes = FrameSizes(AddressAt(light_constants, FrameSizesOffset));
    return target == sizes.images ? sizes.frame : floor((sizes.frame + 1.0) * 0.5);
}

// A place from 0 to 1 across the frame as a coordinate of a scene copy of texels texels, for a
// filtered read.
vec2 FrameCoord(Address light_constants, vec2 place, vec2 texels) {
    const vec2 frame = FrameTarget(light_constants, texels);
    return mix(place, FrameTexel(place * frame, frame, texels) / texels, lessThan(frame, texels));
}

#endif
