// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Places and motions in the view, from the reversed depth and Light's inverse_projection and
// view_to_previous.

// The distance from the eye of a reversed depth.
float DistanceToEye(vec4 inverse_projection, float depth) {
    return 1.0 / (inverse_projection.z * (1.0 - 2.0 * depth) + inverse_projection.w);
}

// A place from 0 to 1 across the frame, in clip space.
vec2 ClipPlace(vec2 uv) {
    return vec2(2.0 * uv.x - 1.0, 1.0 - 2.0 * uv.y);
}

// inverse_scale is inverse_projection's xy.
vec3 PlaceInView(vec2 inverse_scale, vec2 clip_place, float distance_to_eye) {
    return vec3(inverse_scale * distance_to_eye * clip_place, -distance_to_eye);
}

// The motion of a place that moves with the camera: its place in the last frame's clip space less
// its place in this frame's.
vec2 CameraMotion(vec2 inverse_scale, mat4 view_to_previous, vec2 clip_place,
                  float distance_to_eye) {
    const vec4 previous =
        view_to_previous * vec4(PlaceInView(inverse_scale, clip_place, distance_to_eye), 1.0);
    return previous.xy / previous.w - clip_place;
}
