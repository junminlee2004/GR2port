// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The terms of the lit programs' highlight, GGX and Schlick. a2 is the roughness squared, and
// halfway the direction between the ones to the eye and to the light.

const float Pi = 3.14159265;

// How much of the surface faces halfway.
float Ggx(float a2, float n_dot_h) {
    const float d_term = n_dot_h * n_dot_h * (a2 - 1.0) + 1.0;
    return a2 / (Pi * d_term * d_term);
}

// One side of GGX's visibility, toward the eye or toward the light: 1 over the two sides' product.
float VisibilityTerm(float a2, float n_dot) {
    return n_dot + sqrt(a2 + (1.0 - a2) * n_dot * n_dot);
}

// The reflectance along to_point, the direction from the eye: more at a grazing angle.
vec3 Schlick(vec3 reflectance, vec3 to_point, vec3 halfway) {
    const float fresnel = pow(clamp(1.0 + dot(to_point, halfway), 0.0, 1.0), 5.0);
    return reflectance + (1.0 - reflectance) * fresnel;
}
