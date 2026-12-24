// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the game's particle pixel programs read: Scene::ParticleDraw, whose constants are the game's
// PfxBufferCommon, the texture table, the copies of the scene's colour and depth, and the curve
// texture.

#extension GL_EXT_buffer_reference : require
#extension GL_EXT_nonuniform_qualifier : require
#include "address.glsl"
#include "frame_size.glsl"
#include "f16.glsl"
#include "texture_slots.glsl"

// PfxBufferCommon: c_viewMat at 0, c_projMat at 16, their inverses at 32 and 48, c_screenSize
// (width, height, width, height) at 64, c_clipPlane (near, far, far - near) at 68,
// c_materialAttr at 72, c_materialAttr2 at 76, c_index at 80, then c_gpufxUsed, which holds flags.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer ParticleDraw {
    float constants[84];
    uint gpufx_used[4];
};
const uint ParticleDrawBytes = 1216u;
const uint ScreenSize = 64u;
const uint ClipPlane = 68u;
const uint MaterialAttr = 72u;
const uint MaterialAttr2 = 76u;

// The handles of the game's T0 to T3, after the ParticleDraw's constants.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer ParticleTextures {
    uint handles[4];
};
const uint ParticleTexturesOffset = 352u;

layout(set = 0, binding = 0) uniform texture2D textures[];
layout(set = 0, binding = 1) uniform sampler texture_sampler;
layout(set = 1, binding = 0) uniform texture2D curve_texture;
layout(set = 1, binding = 1) uniform sampler curve_sampler;
layout(set = 1, binding = 2) uniform texture2D depth_texture;
layout(set = 1, binding = 3) uniform sampler depth_sampler;
layout(set = 1, binding = 5) uniform texture2D background_texture;
// particle_gpu_push.glsl declares the GPU particle programs' longer block in its place.
#ifndef PARTICLE_GPU_PUSH
// Particles' DrawPush: the draws, and the light's constants in their place.
layout(push_constant) uniform Push {
    Address draws_address;
    layout(offset = 56) Address light_address;
};
#endif
layout(location = 15) flat in uint draw_index;

ParticleDraw Draw() {
    return ParticleDraw(AddressAt(draws_address, draw_index, ParticleDrawBytes));
}

// The pixel's place in the game's render size.
vec2 GamePosition(ParticleDraw draw) {
    const vec2 target =
        FrameTarget(light_address, vec2(textureSize(sampler2D(depth_texture, depth_sampler), 0)));
    return vec2(gl_FragCoord.x * draw.constants[ScreenSize] / target.x,
                gl_FragCoord.y * draw.constants[ScreenSize + 1u] / target.y);
}

// One over the game's render size.
vec2 InverseSize(ParticleDraw draw) {
    return vec2(1.0 / draw.constants[ScreenSize], 1.0 / draw.constants[ScreenSize + 1u]);
}

// A position in the game's render size as a place from 0 to 1 across the frame.
vec2 FramePlace(ParticleDraw draw, vec2 position) {
    return vec2(position.x * (1.0 / draw.constants[ScreenSize]),
                position.y * (1.0 / draw.constants[ScreenSize + 1u]));
}

// A place from 0 to 1 across the frame as a coordinate of the scene's depth copy.
vec2 SceneCoord(vec2 place) {
    return FrameCoord(light_address, place,
                      vec2(textureSize(sampler2D(depth_texture, depth_sampler), 0)));
}

// A place from 0 to 1 across the frame as a coordinate of the scene's colour copy.
vec2 BackgroundCoord(vec2 place) {
    return FrameCoord(light_address, place,
                      vec2(textureSize(sampler2D(background_texture, curve_sampler), 0)));
}

// The game's programs drop a pixel whose alpha is below 2^-23.
void DiscardFaint(float alpha) {
    if (uintBitsToFloat(0x34000000u) > alpha) {
        discard;
    }
}

// How far the scene lies behind the particle, from 0 to 1. The game binds a white depth texture for
// materials whose c_materialAttr.y is 0.
F16 float DepthFade(ParticleDraw draw, vec2 place, float distance) {
    const float depth =
        draw.constants[MaterialAttr + 1u] == 0.0
            ? 1.0
            : 1.0 - textureLod(sampler2D(depth_texture, depth_sampler), SceneCoord(place), 0.0).x;
    const float clip_near = draw.constants[ClipPlane];
    const float clip_far = draw.constants[ClipPlane + 1u];
    const float inverse_range = 1.0 / (clip_far - clip_near);
    const float scale = clip_near * -clip_far * inverse_range;
    return clamp(scale * (1.0 / (-clip_far * inverse_range + depth)) + -distance, 0.0, 1.0);
}

// A curve's value at x from 0 to 1. The curve texture is 2048 texels wide: a curve's low 11 bits
// pick its column, the rest its block of 64 rows.
F16 vec4 CurveColor(uint curve, float x) {
    const float block = float((curve >> 11) << 6);
    const float along = clamp(max(0.0, x), 0.0, 1.0) * 63.0 + block;
    const float column = float(curve & 0x7ffu);
    const vec2 coordinates =
        vec2(clamp((1.0 / 2048.0) * column + 1.0 / 4096.0, 0.0, 1.0),
             clamp((1.0 / 1024.0) * along + 1.0 / 2048.0, 0.0, 1.0));
    return textureLod(sampler2D(curve_texture, curve_sampler), coordinates, 0.0);
}

// Colours the colour by the particle's curve and gives the alpha, coloured by it too and faded.
// c_gpufxUsed.z holds the curve from bit 4, 0 for none, and from bit 18 what picks the place on it:
// 0 the alpha, 1 the vector's length, 2 the fade, 3 the value in thousandths.
F16 float ApplyCurve(ParticleDraw draw, inout F16 vec3 color, F16 float particle_alpha,
                      F16 float fade, vec2 vector, float value, uint curve_offset) {
    F16 float alpha = particle_alpha * fade;
    F16 float fade_scale = fade;
    const uint curve = bitfieldExtract(draw.gpufx_used[2], 4, 14);
    if (curve != 0u) {
        const uint pick = bitfieldExtract(draw.gpufx_used[2], 18, 4);
        F16 float x = clamp(max(0.0, alpha), 0.0, 1.0);
        F16 float alpha_scale = 1.0;
        if (pick != 0u) {
            alpha_scale = alpha;
            if (pick == 1u) {
                x = clamp(sqrt(vector.y * vector.y + vector.x * vector.x), 0.0, 1.0);
            } else if (pick == 2u) {
                x = fade;
                fade_scale = 1.0;
            } else if (pick == 3u) {
                x = clamp(0.001 * value, 0.0, 1.0);
            } else {
                x = 0.0;
            }
        }
        const F16 vec4 curve_color = CurveColor(curve + curve_offset, x);
        color = curve_color.rgb * color;
        alpha = alpha_scale * curve_color.a;
    }
    return fade_scale * alpha;
}

// ApplyCurve, the alpha discarded below 2^-23 before and after c_materialAttr2.w.
F16 float ApplyCurveOrDiscard(ParticleDraw draw, inout F16 vec3 color, F16 float particle_alpha,
                               F16 float fade, vec2 vector, float value, uint curve_offset) {
    F16 float alpha = ApplyCurve(draw, color, particle_alpha, fade, vector, value, curve_offset);
    DiscardFaint(alpha);
    alpha = draw.constants[MaterialAttr2 + 3u] * alpha;
    DiscardFaint(alpha);
    return alpha;
}

// The colour premultiplied by the alpha, with alpha times 1 - c_materialAttr.x, as halves.
F16 vec4 Premultiplied(ParticleDraw draw, F16 vec3 color, F16 float alpha) {
    const F16 vec3 premultiplied = color * alpha;
    const F16 float coverage = clamp((1.0 - draw.constants[MaterialAttr]) * alpha, 0.0, 1.0);
#ifdef F16_VALUES
    return vec4(premultiplied, coverage);
#else
    return vec4(unpackHalf2x16(packHalf2x16(premultiplied.rg)),
                unpackHalf2x16(packHalf2x16(vec2(premultiplied.b, coverage))));
#endif
}

// The scene's colour behind a blur or distortion particle, coloured and faded by the particle's
// curve and alpha, premultiplied.
F16 vec4 SceneColor(ParticleDraw draw, F16 vec3 color, F16 float particle_alpha,
                     F16 float fade, vec2 vector, float value, uint curve_offset) {
    const F16 float alpha =
        ApplyCurveOrDiscard(draw, color, clamp(max(0.0, particle_alpha), 0.0, 1.0), fade, vector,
                            value, curve_offset);
    return Premultiplied(draw, color, alpha);
}
