// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's arc cosine: a polynomial of 1 + x times its root, from pi, for x up to 0, and of
// 1 - x times its negated root above.

// The polynomial of t, which is 1 + signed_x.
float AcosPolynomial(float signed_x, float t) {
    const float t2 = t * t;
    const float t3 = t * t2;
    float high = fma(signed_x, uintBitsToFloat(0xbb2ffdb3u), uintBitsToFloat(0xbb2ffdb3u));
    high = t3 * uintBitsToFloat(0xb9c90930u) + high;
    float low = fma(signed_x, uintBitsToFloat(0xbdf15befu), uintBitsToFloat(0xbdf15befu));
    high = uintBitsToFloat(0xbc014caeu) + high;
    const float middle = uintBitsToFloat(0xb921c939u) * t2 + uintBitsToFloat(0xba8197e8u);
    low = t2 * uintBitsToFloat(0xbcd93924u) + low;
    low = uintBitsToFloat(0xbfb504f3u) + low;
    high = middle * t2 + high;
    return high * t3 + low;
}

float GameAcos(float x) {
    float angle;
    if (0.0 >= x) {
        const float t = 1.0 + x;
        angle = sqrt(t) * AcosPolynomial(x, t) + uintBitsToFloat(0x40490fdbu);
    } else {
        const float t = 1.0 - x;
        angle = (1.0 / -(1.0 / sqrt(t))) * AcosPolynomial(-x, t);
    }
    return angle;
}
