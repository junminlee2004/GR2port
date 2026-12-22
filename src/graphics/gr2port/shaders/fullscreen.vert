// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#ifdef WINDOW
#extension GL_GOOGLE_include_directive : require

#include "window_turn.glsl"
#endif

layout(location = 0) out vec2 position;

// A triangle over the whole target, behind everything in reverse depth. position stays the
// picture's where the target, with WINDOW, is turned from it.
void main() {
    position = vec2(float((gl_VertexIndex & 1) * 4 - 1), float((gl_VertexIndex & 2) * 2 - 1));
#ifdef WINDOW
    gl_Position = vec4(TurnedPosition(position), 0.0, 1.0);
#else
    gl_Position = vec4(position, 0.0, 1.0);
#endif
}
