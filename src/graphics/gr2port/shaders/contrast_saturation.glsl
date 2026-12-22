// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#extension GL_EXT_control_flow_attributes : require

// A colour of the finished picture with the player's contrast and saturation, each given as its
// distance from 100%: at 0 and 0 the colour stays as it is. The contrast bends the colour along an
// S curve that keeps black and white, so nothing clips; the curve's slope at middle grey is the
// contrast. The saturation then moves the colour away from its own grey, or towards it.
vec3 ContrastSaturation(vec3 color, float contrast, float saturation) {
    // At 0 and 0, where most players leave them, every pixel skips the arithmetic.
    [[branch]] if (contrast == 0.0 && saturation == 0.0) {
        return clamp(color, 0.0, 1.0);
    }
    color += 2.0 * contrast * (smoothstep(0.0, 1.0, color) - color);
    const float grey = dot(color, vec3(0.2126, 0.7152, 0.0722));
    return clamp(color + saturation * (color - grey), 0.0, 1.0);
}
