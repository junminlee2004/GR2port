// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The light of the game's lit particle pixel programs: the light's constants
// (Scene::ParticleLight), the directional light's wrapped term, and the point lights of the
// pixel's cell of LightCompute's grid. Define PARTICLE_PUSH_LIGHTS and include
// particle_gpu_push.glsl first.

#include "f16.glsl"

// The light's constants: the directional light's colour (0 to 2), its direction (4 to 6), the
// depth's linear terms (10, 11) and the count of a cell's point lights to take (12).
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer LightConstants {
    float words[16];
};
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer LightGridWords {
    uint words[];
};

// LightCompute's grid of 60 x 36 x 8 cells: word 0 holds the light indices to a cell, and the cells
// follow from word LightGridHeader.
const uint LightGridHeader = 4u;
const uint LightGridCells = 60u * 36u * 8u;

uint CellEntries() {
    return LightGridWords(light_grid_address).words[0];
}

// How a material shifts the lights' luma by LumaShifted: the directional light's where x is not 0
// and each point light's where y is not 0, both by y held to -1 to 1.
const vec2 NoLightShift = vec2(0.0);

// The colour held to 0 to 1 with its Rec. 709 luma moved by the amount (-1 to 1): by amount /
// (1 - luma) above 0, by amount / luma below. The way back is the game's: red comes from the blue
// difference and blue from the red.
F16 vec3 LumaShifted(F16 vec3 color, F16 float amount) {
    const F16 vec3 held = clamp(max(vec3(0.0), color), 0.0, 1.0);
    F16 float luma = clamp(0.0722 * held.b + (held.g * 0.7152 + 0.2126 * held.r), 0.0, 1.0);
    if (0.0 < amount) {
        const F16 float rest = 1.0 - luma;
        luma = (uintBitsToFloat(0x34000000u) < rest ? (1.0 / rest) * amount : 0.0) + luma;
    } else {
        luma = (uintBitsToFloat(0x34000000u) < luma ? (1.0 / luma) * amount : 0.0) + luma;
    }
    const F16 float blue_difference = 0.5 * held.b + (held.g * -0.385428 + -0.114572 * held.r);
    const F16 float red_difference = held.b * -0.045847 + (held.g * -0.454153 + 0.5 * held.r);
    return vec3(blue_difference * 1.5748 + luma,
                red_difference * -0.187324 + (blue_difference * -0.468124 + luma),
                red_difference * 1.18556 + luma);
}

// The directional light's colour, shifted as the shift asks, times its wrapped term at the cosine:
// (0.5 cosine + 0.5)^2 times 3 / (4 pi), with the cosine at least 0.
F16 vec3 DirectionalDiffuse(LightConstants light, F16 float cosine, vec2 shift) {
    const F16 float wrapped = 0.5 * max(0.0, cosine) + 0.5;
    F16 vec3 color = vec3(light.words[0], light.words[1], light.words[2]);
    if (shift.x != 0.0) {
        color = LumaShifted(color, clamp(shift.y, -1.0, 1.0));
    }
    return color * (0.238732412 * (wrapped * wrapped));
}

// The game's conversion to an unsigned integer: NaN gives 0, other values are clamped.
uint LightUint(float value) {
    return isnan(value) ? 0u : uint(clamp(value, 0.0, 4294967040.0));
}

// The first light index of the pixel's cell: the screen's 60x36 tile at the place (0 to 1) in the
// slice of its view depth past the near plane, CellEntries() indices a cell.
uint LightCellFirst(LightConstants light, vec2 place) {
    const float ndc = 2.0 * (1.0 - gl_FragCoord.z) + -1.0;
    const float depth = 1.0 / (light.words[10] * ndc + light.words[11]) -
                        1.0 / (light.words[11] - light.words[10]);
    const uint slice = uint(clamp(int(LightUint(floor(log2(depth)))), 0, 7));
    const uint row = LightUint(36.0 * place.y);
    const uint column = LightUint(60.0 * place.x);
    return LightGridHeader + CellEntries() * (column + 60u * row + 2160u * slice);
}

// Light k of the cell, of a grid with entries indices a cell, 0xffffffff past the grid's words;
// the cell's list ends at the first 0xffffffff.
uint CellLight(uint first, uint k, uint entries) {
    const uint at = (first + k) & 0x3fffffffu;
    const uint end = LightGridHeader + LightGridCells * entries;
    return at < end ? LightGridWords(light_grid_address).words[min(at, end - 1u)] : 0xffffffffu;
}

// A point light (48 bytes: f3Position, fOuterRadius, f3Color, fInnerRadius, fAttenuation), its
// words 0 past the lights' 24576 words.
struct PointLight {
    vec3 position;
    float outer;
    vec3 color;
    float inner;
    float attenuation;
};

uint PointLightWord(uint word) {
    return word < 24576u ? LightGridWords(point_lights_address).words[min(word, 24575u)] : 0u;
}

vec3 PointLightVector(uint word) {
    return uintBitsToFloat(
        uvec3(PointLightWord(word), PointLightWord(word + 1u), PointLightWord(word + 2u)));
}

PointLight ReadPointLight(uint index) {
    const uint bytes = 48u * index;
    PointLight light;
    light.position = PointLightVector(bytes >> 2);
    light.outer = uintBitsToFloat(PointLightWord((bytes + 12u) >> 2));
    light.color = PointLightVector((bytes + 16u) >> 2);
    light.inner = uintBitsToFloat(PointLightWord((bytes + 28u) >> 2));
    light.attenuation = uintBitsToFloat(PointLightWord((bytes + 32u) >> 2));
    return light;
}

// The part of a point light that fades at the distance: from 0 at its inner radius to 1 at its
// outer, to the power of its attenuation.
F16 float PointLightFaded(PointLight light, float distance) {
    const float falloff =
        min(1.0, (1.0 / (light.outer - light.inner)) * max(0.0, distance - light.inner));
    return exp2(light.attenuation * log2(abs(falloff)));
}

// A point light's colour, shifted as the shift asks.
F16 vec3 PointLightColor(PointLight light, vec2 shift) {
    return shift.y != 0.0 ? LumaShifted(light.color, clamp(shift.y, -1.0, 1.0)) : light.color;
}

// The sign of the tangent's w as -1, 0 or 1.
float Handedness(float w) {
    return float((0.0 < w ? 1 : 0) - (0.0 > w ? 1 : 0));
}
