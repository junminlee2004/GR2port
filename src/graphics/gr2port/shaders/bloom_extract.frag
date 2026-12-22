// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require

#include "scene.glsl"

layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D scene_depth;
#ifdef LIST
// For Motion Warp, which moves the bloom of the Character list and the enemies with them
// (Look::ListBloomView): the characters' depth and their measured motion, which tell the pixels
// the scene shows them at, the blocks they may show in (Velocity::CharacterBlocksView), and the
// world behind them with its distance from the eye in alpha (FrameGeneration::CopyBehind).
layout(set = 0, binding = 2) uniform sampler2D character_depth;
layout(set = 0, binding = 3) uniform sampler2D character_motion;
layout(set = 0, binding = 4, r32ui) uniform readonly uimage2D blocks;
layout(set = 0, binding = 5) uniform sampler2D behind;
#endif

layout(push_constant) uniform Constants {
    Grade grade;
    // One pixel of the scene in texture coordinates.
    vec2 scene_pixel;
#ifdef LIST
    Light light;
#endif
#ifdef METER
    // The exposure's meter, and the pixel of each 8x8 tile it takes this frame (luminance.comp);
    // at -8, the frame has the meter's own pass.
    Meter meter;
    ivec2 meter_offset;
#endif
};

layout(location = 0) in vec2 position;

layout(location = 0) out vec4 color;
#ifdef LIST
// The bright pass of the world without the characters: color's own but where one of the texel's
// samples is theirs, which color's alpha tells by its sign, its size the depth term.
layout(location = 1) out vec4 world_color;

// The characters' depth shows where it is at least this share of the scene's.
const float ShownDepth = 0.999;
// The least size of a negative alpha, which keeps the sign of a depth term of 0.
const float ListLeast = 1.0 / 16384.0;
// A block's side in pixels (Velocity::CharacterBlockPixels).
const int BlockPixels = 32;
// The four samples' places in scene pixels from the texel's centre.
const vec2 Samples[4] = vec2[4](vec2(1.0, 1.0), vec2(-1.0, 1.0), vec2(1.0, -1.0), vec2(-1.0, -1.0));
#endif

// Whether the frame is smaller than the scene's images, and its last texel centre in them.
bool g_shrunk;
vec2 g_last;

vec2 InFrame(vec2 uv) {
    return g_shrunk ? min(uv, g_last) : uv;
}

// The share past a soft edge, by the game's smooth curve.
float SoftStep(float start, float end, float value) {
    const float t = clamp((value - start) / (end - start), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// The game's bright pass of c, the brightest of a texel's samples, at depth, the game's depth of
// the texel: kept by its own level and by its luma, raised to a power and scaled by a weight of
// depth. Alpha keeps the depth term for the blur's width.
vec4 Bright(vec3 c, float depth) {
    const float luma = dot(c, vec3(0.298912, 0.586611, 0.114478));
    const float gate = SoftStep(grade.bloom_low.w, grade.bloom_high.w, luma);
    const vec3 kept = c *
                      vec3(SoftStep(grade.bloom_low.r, grade.bloom_high.r, c.r),
                           SoftStep(grade.bloom_low.g, grade.bloom_high.g, c.g),
                           SoftStep(grade.bloom_low.b, grade.bloom_high.b, c.b)) *
                      gate;
    const vec4 depths = grade.bloom_depths;
    const float scale =
        grade.bloom_correction.z * (1.0 - SoftStep(depths.x, depths.y, depth)) +
        grade.bloom_correction.w * SoftStep(depths.z, depths.w, depth);
    return vec4((1.0 + scale) * pow(abs(kept), vec3(grade.bloom_correction.x)), depth);
}

// The game's bloom bright pass (PS 0x1bb9644) into a quarter-size image: the brightest of four
// samples one scene pixel away.
void main() {
    vec2 uv = 0.5 * position + 0.5;
    // A frame smaller than the scene's images (DynamicResolution) lies in their top left: the
    // bloom keeps its own size and reads the frame's place, at most its last texel centre.
    const vec2 image = vec2(textureSize(scene, 0));
    g_shrunk = any(lessThan(grade.scene_size, image));
    g_last = (grade.scene_size - 0.5) / image;
    if (g_shrunk) {
        uv *= grade.scene_size / image;
    }
    // Reverse depth to the game's depth, 1 far.
    const float depth =
        pow(abs(1.0 - texture(scene_depth, InFrame(uv)).r), grade.bloom_correction.y);
#ifdef LIST
    vec3 samples[4];
    for (int i = 0; i < 4; i++) {
        samples[i] = texture(scene, InFrame(uv + Samples[i] * scene_pixel)).rgb;
    }
    const vec3 c = max(max(samples[0], samples[1]), max(samples[2], samples[3]));
#else
    const vec3 c = max(max(texture(scene, InFrame(uv + scene_pixel)).rgb,
                           texture(scene, InFrame(uv + vec2(-scene_pixel.x, scene_pixel.y))).rgb),
                       max(texture(scene, InFrame(uv + vec2(scene_pixel.x, -scene_pixel.y))).rgb,
                           texture(scene, InFrame(uv - scene_pixel)).rgb));
#endif
    color = Bright(c, depth);
#ifdef METER
    // The meter's pixel of a tile lies under one of the tile's four texels here.
    const ivec2 texel = ivec2(gl_FragCoord.xy);
    const ivec2 pixel = min(8 * (texel >> 1) + meter_offset, ivec2(grade.scene_size) - 1);
    if ((pixel >> 2) == texel) {
        const float luminance = dot(texelFetch(scene, pixel, 0).rgb, vec3(0.299, 0.587, 0.114));
        atomicAdd(meter.log_sum, int(round(log(max(luminance, 1e-6)) * MeterScale)));
    }
#endif
#ifdef LIST
    world_color = color;
    // The samples take the pixels within 3 of the texel's centre: none is the characters' where
    // none of those pixels' blocks may show them.
    const ivec2 centre = ivec2(InFrame(uv) * image);
    const ivec2 last_block = imageSize(blocks) - 1;
    bool may_show = false;
    for (int i = 0; i < 4; i++) {
        const ivec2 corner = max(centre + ivec2(i % 2 == 0 ? -3 : 2, i < 2 ? -3 : 2), ivec2(0));
        if (imageLoad(blocks, min(corner / BlockPixels, last_block)).r != 0u) {
            may_show = true;
        }
    }
    if (!may_show) {
        return;
    }
    // A sample is the characters' where the scene shows them at one of its four pixels, and the
    // world's own is then the world behind them there.
    bool listed = false;
    vec3 world = vec3(0.0);
    for (int i = 0; i < 4; i++) {
        const vec2 at = InFrame(uv + Samples[i] * scene_pixel);
        const vec4 scene_depths = textureGather(scene_depth, at, 0);
        const vec4 character_depths = textureGather(character_depth, at, 0);
        const vec4 measured = textureGather(character_motion, at, 3);
        bool shown = false;
        for (int j = 0; j < 4; j++) {
            if (scene_depths[j] > 0.0 && character_depths[j] >= ShownDepth * scene_depths[j] &&
                measured[j] != 0.0) {
                shown = true;
            }
        }
        vec3 sample_colour = samples[i];
        if (shown) {
            listed = true;
            sample_colour = texture(behind, at).rgb;
        }
        world = i == 0 ? sample_colour : max(world, sample_colour);
    }
    if (listed) {
        // The copy's distance to the reversed depth it came from, then to the game's depth.
        const float distance_to_eye = texture(behind, InFrame(uv)).a;
        const float world_depth =
            0.5 * (1.0 - (1.0 / distance_to_eye - light.inverse_projection.w) /
                             light.inverse_projection.z);
        world_color = Bright(world, pow(abs(1.0 - world_depth), grade.bloom_correction.y));
        color.a = -max(depth, ListLeast);
    }
#endif
}
