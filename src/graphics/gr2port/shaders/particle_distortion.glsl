// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the game's distortion particle programs share beside particle_pixel.glsl: the distortion map
// in T0 and the scene read a step along its direction.

#extension GL_EXT_nonuniform_qualifier : require

#include "particle_pixel.glsl"

#include "texture_slots.glsl"
layout(set = 0, binding = 0) uniform texture2D textures[];
layout(set = 0, binding = 1) uniform sampler texture_sampler;

// The handles of the game's T0 to T3, at byte 352 of the ParticleDraw, after the constants.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer ParticleTextures {
    uint handles[4];
};
const uint ParticleTexturesOffset = 352u;

// The distortion map at the place, from -1 to 1. Where c_gpufxUsed.z's bit 3 is set, it holds only
// its w, in red, and its x, y and z are 1. The game clears the lowest bit of the place's x.
vec4 DistortionMap(ParticleDraw draw, vec2 place) {
    const uint handle = ParticleTextures(AddressAt(draws_address, draw_index, ParticleDrawBytes,
                                                   ParticleTexturesOffset))
                            .handles[0];
    const vec2 at = vec2(uintBitsToFloat(floatBitsToUint(place.x) & ~1u), place.y);
    vec4 map;
    if (bitfieldExtract(draw.gpufx_used[2], 3, 1) != 0u) {
        map = vec4(
            1.0, 1.0, 1.0,
            texture(sampler2D(textures[nonuniformEXT(handle & TextureSlotMask)], texture_sampler),
                    at, 0.0)
                .x);
    } else {
        map = texture(sampler2D(textures[nonuniformEXT(handle & TextureSlotMask)], texture_sampler),
                      at, 0.0);
    }
    return 2.0 * map + -1.0;
}

// The direction the map points across the picture: its x and y over the length of all four of
// its values, y turned for the texture's.
vec2 DistortionDirection(vec4 map) {
    const float inverse_length =
        1.0 / sqrt(map.w * map.w + (map.z * map.z + (map.y * map.y + map.x * map.x)));
    return vec2(inverse_length * map.x, -inverse_length * map.y);
}

// The scene's colour at the position moved a step along the direction.
vec4 SceneTap(vec2 position, vec2 direction, float step, vec2 inverse_size) {
    return textureLod(sampler2D(background_texture, curve_sampler),
                      BackgroundCoord(vec2(inverse_size.x * (direction.x * step + position.x),
                                           inverse_size.y * (direction.y * step + position.y))),
                      0.0);
}

// The scene's red, green and blue, each moved ten times its own strength along the direction.
vec3 DistortedScene(vec2 position, vec2 direction, vec3 strengths, vec2 inverse_size) {
    const float red = SceneTap(position, direction, 10.0 * strengths.x, inverse_size).r;
    const float blue = SceneTap(position, direction, 10.0 * strengths.z, inverse_size).b;
    const float green = SceneTap(position, direction, 10.0 * strengths.y, inverse_size).g;
    return vec3(red, green, blue);
}
