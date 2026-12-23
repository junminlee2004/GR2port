// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's UI program 0x1b73200: the vertex colour, premultiplied by its alpha.
#version 460
#extension GL_GOOGLE_include_directive : require

#include "ui_pixel.glsl"

layout(location = 0) in vec4 attr0;
layout(location = 0) out vec4 color0;

void UI_SHADE() {
    color0 = Export(Premultiply(attr0.xyz, attr0.w));
}
