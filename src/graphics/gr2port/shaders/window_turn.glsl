// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// How the target is turned from the picture it shows (window_turn.h): 0 for not at all, 1 for a quarter
// clockwise, 2 for a quarter counterclockwise.
layout(constant_id = 101) const uint Turn = 0u;

// Where a clip space position of the picture lies in the target.
vec2 TurnedPosition(vec2 position) {
    return Turn == 1u   ? vec2(-position.y, position.x)
           : Turn == 2u ? vec2(position.y, -position.x)
                        : position;
}

// The pixel of a picture of size that the target's pixel shows, each from its first one.
ivec2 UprightPixel(ivec2 pixel, ivec2 size) {
    return Turn == 1u   ? ivec2(pixel.y, size.y - 1 - pixel.x)
           : Turn == 2u ? ivec2(size.x - 1 - pixel.y, pixel.x)
                        : pixel;
}
