// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What a GPU particle's material gives it at its place on its curves, the same at every pixel of a
// sprite: the pixel programs work these out per pixel, and sprite.vert's material variant once a
// corner for the fog passes. Define MaterialWord, MaterialVector and CurveColor first.

// A material's words: the dissolve's threshold and its full mark, its four erosion values, the
// depth fade's scale, the fog's three scales, the lights' shift, the curves that replace those
// where they are above 0, and the first material of the particle's set.
const uint MaterialDissolve = 0u;
const uint MaterialErosion = 4u;
const uint MaterialFadeScale = 8u;
const uint MaterialFog = 24u;
const uint MaterialLightShift = 28u;
const uint MaterialDissolveCurve = 120u;
const uint MaterialErosionCurve = 121u;
const uint MaterialFadeCurve = 122u;
const uint MaterialFogCurve = 126u;
const uint MaterialLightShiftCurve = 127u;
const uint MaterialSetFirst = 132u;

// A material's curve at x, offset by the particle's curve, where the curve is above 0; else the
// default.
vec4 MaterialCurve(uint material, uint curve_word, uint curve_offset, float x, vec4 fallback) {
    const uint curve = MaterialWord(material, curve_word);
    return 0u < curve ? CurveColor(curve + curve_offset, x) : fallback;
}

// The depth fade's scale at x: the material's scale, 0.3 where that is below 2^-23, or its curve.
float CurvedFadeScale(uint material, uint curve_offset, float x) {
    const float stored = uintBitsToFloat(MaterialWord(material, MaterialFadeScale));
    return MaterialCurve(material, MaterialFadeCurve, curve_offset, x,
                         vec4(uintBitsToFloat(0x34000000u) > stored ? 0.3 : stored))
        .x;
}

// The material's dissolve at x: its threshold, -1 where its value is below 2^-23 and else a
// hundredth of it, and its full mark.
vec2 CurvedThreshold(uint material, uint curve_offset, float x) {
    const vec4 dissolve = MaterialCurve(material, MaterialDissolveCurve, curve_offset, x,
                                        MaterialVector(material, MaterialDissolve));
    return vec2(uintBitsToFloat(0x34000000u) > dissolve.x ? -1.0 : 0.01 * dissolve.x, dissolve.y);
}

// The material's four erosion values at x.
vec4 CurvedErosion(uint material, uint curve_offset, float x) {
    return MaterialCurve(material, MaterialErosionCurve, curve_offset, x,
                         MaterialVector(material, MaterialErosion));
}

// The material's shift of the lights at x (see NoLightShift): each of its two values 0 below
// 2^-23, else held to 0 to 2, less 1.
vec2 CurvedLightShift(uint material, uint curve_offset, float x) {
    const vec4 shift = MaterialCurve(material, MaterialLightShiftCurve, curve_offset, x,
                                     MaterialVector(material, MaterialLightShift));
    return vec2(uintBitsToFloat(0x34000000u) > shift.x ? 0.0 : -1.0 + clamp(shift.x, 0.0, 2.0),
                uintBitsToFloat(0x34000000u) > shift.y ? 0.0 : -1.0 + clamp(shift.y, 0.0, 2.0));
}

// The material's scales of the fog at x, each 1 below 2^-23: of the volumetric fog's texture
// (x), of the fog's colour (y) and of its strength (z).
vec3 CurvedFogScale(uint material, uint curve_offset, float x) {
    const vec4 scale = MaterialCurve(material, MaterialFogCurve, curve_offset, x,
                                     MaterialVector(material, MaterialFog));
    return vec3(uintBitsToFloat(0x34000000u) > scale.x ? 1.0 : scale.x,
                uintBitsToFloat(0x34000000u) > scale.y ? 1.0 : scale.y,
                uintBitsToFloat(0x34000000u) > scale.z ? 1.0 : scale.z);
}
