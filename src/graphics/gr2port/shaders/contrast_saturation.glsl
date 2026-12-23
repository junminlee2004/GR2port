// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#extension GL_EXT_control_flow_attributes : require

// The finished picture's colour with the player's contrast and saturation, each as its distance
// from 100%. The contrast is the slope at middle grey of an S curve that keeps black and white; the
// saturation moves the colour away from its own grey, or towards it.
vec3 ContrastSaturation(vec3 color, float contrast, float saturation) {
    // The default settings skip the arithmetic.
    [[branch]] if (contrast == 0.0 && saturation == 0.0) {
        return clamp(color, 0.0, 1.0);
    }
    color += 2.0 * contrast * (smoothstep(0.0, 1.0, color) - color);
    const float grey = dot(color, vec3(0.2126, 0.7152, 0.0722));
    return clamp(color + saturation * (color - grey), 0.0, 1.0);
}
