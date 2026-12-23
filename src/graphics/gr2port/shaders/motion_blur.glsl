// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's MotionBlur compression (CS 0x1c311c4) of a pixel's motion: its length in pixels of an
// image of size and a depth term from the view's inverse z, both scaled by 1/32. Each float step
// follows the program's own.
vec2 Compress(vec2 velocity, vec2 size, float scale, float inverse_view_z) {
    const float moved_y = (scale * size.y) * velocity.y;
    const float moved_x = ((size.x * scale) * velocity.x) * 0.5;
    const float half_y = -0.5 * moved_y;
    const float length2 = half_y * half_y + moved_x * moved_x;
    const float speed = 0.03125 * sqrt(max(uintBitsToFloat(0x358637bdu), length2));
    const float reach = min(1.0, 0.03125 * (1.0 / inverse_view_z));
    return vec2(speed, reach);
}
