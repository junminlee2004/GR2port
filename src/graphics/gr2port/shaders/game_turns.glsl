// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's angles and turns.

#ifndef GAME_TURNS_GLSL
#define GAME_TURNS_GLSL

// The game's sine and cosine of an angle in turns.
float TurnSin(float turns) {
    return sin(6.283185307 * fract(turns));
}

float TurnCos(float turns) {
    return cos(6.283185307 * fract(abs(turns)));
}

// The quaternion of angles in degrees about x, then y, then z (half angles; cos = sin(a + pi/2)
// with the add left to the driver).
vec4 EulerTurn(vec3 degrees) {
    const float k = uintBitsToFloat(0x3c0efa35u);
    const float to_turns = uintBitsToFloat(0x3e22f983u);
    const float quarter = uintBitsToFloat(0x3fc90fdbu);
    const float cos_y = TurnSin(to_turns * (k * degrees.y + quarter));
    const float cos_x = TurnSin(to_turns * (k * degrees.x + quarter));
    const float sin_y = TurnSin(to_turns * (k * degrees.y));
    const float sin_x = TurnSin(to_turns * (k * degrees.x));
    const float cos_z = TurnSin(to_turns * (k * degrees.z + quarter));
    const float sin_z = TurnSin(to_turns * (k * degrees.z));
    const float cy_cx = cos_y * cos_x;
    const float cy_sx = cos_y * sin_x;
    const float sy_cx = sin_y * cos_x;
    const float sy_sx = sin_y * sin_x;
    return vec4(fma(sy_sx, sin_z, cos_z * cy_cx), fma(sy_cx, sin_z, cos_z * cy_sx),
                fma(cy_sx, sin_z, cos_z * sy_cx), fma(sy_sx, cos_z, sin_z * cy_cx));
}

// An angle from -2 pi to 2 pi brought into -pi to pi.
float WrapAngle(float a) {
    float wrapped = uintBitsToFloat(0xc0c90fdbu) + a;
    if (!(a >= uintBitsToFloat(0x40490fdbu))) {
        wrapped = a;
        if (uintBitsToFloat(0xc0490fdbu) >= a) {
            wrapped = uintBitsToFloat(0x40c90fdbu) + a;
        }
    }
    return wrapped;
}

#endif
