// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's arithmetic that many programs share.

#ifndef GAME_MATH_GLSL
#define GAME_MATH_GLSL

// The game's unsigned division: all ones for a divisor of 0.
uint GameDivide(uint n, uint d) {
    return d != 0u ? n / d : 0xffffffffu;
}

// The remainder that goes with GameDivide: n itself for a divisor of 0.
uint GameModulo(uint n, uint d) {
    return n - GameDivide(n, d) * d;
}

// The game's conversion to an unsigned integer: NaN gives 0, other values are clamped to the uint
// range.
uint GameUint(float value) {
    return isnan(value) ? 0u : uint(clamp(value, 0.0, 4294967040.0));
}

// The game's programs clear the lowest bit of a texture coordinate's x before some reads.
float LowBitCleared(float x) {
    return uintBitsToFloat(floatBitsToUint(x) & ~1u);
}

#endif
