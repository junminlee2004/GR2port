// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require

#include "dynamic_frame.glsl"
#include "scene.glsl"

layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D bloom;
#ifdef COMPOSITE
// Texel i holds i in each channel, read through sRGB as the composite reads the picture.
layout(set = 0, binding = 2) uniform sampler2D decode;
#endif

layout(push_constant) uniform Constants {
    Grade grade;
    Meter meter;
#if defined(COMPOSITE) && defined(SPEEDUPS)
    // composite.frag's: each channel's knots with the first and the last repeated.
    float curve_knots[3][9];
#endif
};

layout(location = 0) in vec2 position;

layout(location = 0) out vec4 color;
#ifdef HUDLESS
// The picture again, for frame generation, which moves it without the HUD.
layout(location = 1) out vec4 hudless;
#endif

#ifdef ENCODE
#include "picture_encode.glsl"

// x rounded toward zero to a 16-bit float, as Adreno and Apple GPUs write floats into the toned
// scene's R16G16B16A16_SFLOAT image. The composite reads the encoded picture in 8 bits, where a
// float under the smallest normal one is 0 and one over the largest is 1, however they round.
float Half(float x) {
#ifndef COMPOSITE
    const float a = abs(x);
    if (a < uintBitsToFloat(0x38800000u)) {
        return trunc(x * 16777216.0) * (1.0 / 16777216.0);
    }
    if (a >= 65504.0 && a <= uintBitsToFloat(0x7f7fffffu)) {
        return sign(x) * 65504.0;
    }
#endif
    return uintBitsToFloat(floatBitsToUint(x) & 0xffffe000u);
}
#endif

#ifdef COMPOSITE
#include "composite.glsl"

// A channel of the picture as the composite reads it: its encoding stored in 8 bits, then read
// through sRGB.
float Read(float encoded) {
    const float stored = floor(clamp(encoded, 0.0, 1.0) * 255.0 + 0.5);
    return texture(decode, vec2((stored + 0.5) / 256.0, 0.5)).r;
}
#endif

// The game's Tonemap program: a filmic curve scaled so a white of 11.2 maps to 1, then the bloom.
// Alpha holds the luma that the antialias program reads.
void main() {
    vec2 texcoord = 0.5 * position + 0.5;
    vec2 scene_coord = texcoord;
#ifndef COMPOSITE
    // The composite's frame fills the scene's images.
    const vec2 image = vec2(textureSize(scene, 0));
    if (DynamicFrame != 0u && any(lessThan(grade.scene_size, image))) {
        // A frame smaller than the scene's images (DynamicResolution) lies in their top left. The
        // pass draws a border past it that repeats its last texels, as the images' edge reads.
        const vec2 place = min(gl_FragCoord.xy, grade.scene_size - 0.5);
        texcoord = place / grade.scene_size;
        scene_coord = place / image;
    }
#endif
    const vec3 x = max(texture(scene, scene_coord).rgb, vec3(0.0)) * meter.exposure;
    const vec3 curve = ((0.22 * x + 0.03) * x + 0.002) / ((0.22 * x + 0.3) * x + 0.06);
    vec3 toned = 2.3060 * curve - 0.07687;
    if (grade.bloom_strength.w != 0.0) {
        toned += grade.bloom_strength.rgb * texture(bloom, texcoord).rgb;
    }
#if defined(COMPOSITE)
    // The composite of the picture that ENCODE writes, at this pixel.
    const vec3 picture = vec3(Read(Encode(Half(toned.r))), Read(Encode(Half(toned.g))),
                              Read(Encode(Half(toned.b))));
    color = vec4(Composite(picture), 1.0);
#ifdef HUDLESS
    hudless = color;
#endif
#elif defined(ENCODE)
    // The picture as antialias_off.comp encodes it from the toned scene's image.
    color = vec4(Encode(Half(toned.r)), Encode(Half(toned.g)), Encode(Half(toned.b)),
                 Half(dot(toned, vec3(0.299, 0.587, 0.114))));
#else
    color = vec4(toned, dot(toned, vec3(0.299, 0.587, 0.114)));
#endif
}
