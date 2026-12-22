// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's UI program 0x1b77580: the sprite in ui_sprite.glsl.
#version 460
#extension GL_GOOGLE_include_directive : require

#ifdef SPEEDUPS
#define UI_SPRITE_VALUES
#endif
#include "ui_sprite.glsl"

layout(location = 0) in vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 0) out vec4 color0;

void UI_SHADE() {
#ifdef SPEEDUPS
    // The vertex program passes what the sprite reads of the draw. A blanked block's pixels are
    // dropped, as PixelConstants drops them.
    if ((g_sprite_texture.y & 0x80000000u) != 0u) {
        discard;
    }
    const vec4 sprite = Sprite(g_sprite_texture, uintBitsToFloat(g_sprite_constants), attr0,
                               attr1.xy, ~0u);
#else
    UiDraw draw = Draw();
    const vec4 sprite = Sprite(draw, PixelConstants(draw), attr0, attr1.xy, ~0u);
#endif
    color0 = Export(Premultiply(sprite.rgb, sprite.a));
#ifdef SPEEDUPS
    if ((g_sprite_texture.y & 0x40000000u) != 0u) {
        color0.a = 0.0;
    }
#endif
#ifdef ADDS
    // The run's blend adds the colour to the target's and keeps the target's alpha, so a pixel
    // whose colour is 0 leaves the target as it is: dropped, it neither reads nor writes it.
    if (color0.rgb == vec3(0.0)) {
        discard;
    }
#endif
}
