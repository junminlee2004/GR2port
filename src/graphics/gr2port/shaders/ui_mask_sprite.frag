// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's UI program 0x1b798e0, a comic panel's sprite: ui_sprite.glsl's sprite where the red of
// the second texture, the mask target, lies between constants 8 and 9: the panel's number. The
// mask's green times constant 10 plus constant 11 fades the sprite; with constant 10 at 0 the
// sprite shows where the green reaches constant 11. The program clears the lowest bit of each
// sprite sample's x. The discard comes last: the game's dropped pixels read the sprite as helpers.
#version 460
#extension GL_GOOGLE_include_directive : require

#include "ui_sprite.glsl"

layout(location = 0) in vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 0) out vec4 color0;

const uint XBits = ~1u;

void UI_SHADE() {
    UiDraw draw = Draw();
    UiConstants constants = PixelConstants(draw);
    const vec2 place = vec2(constants.constants[4] * gl_FragCoord.x * pixel_scale.x,
                            constants.constants[5] * gl_FragCoord.y * pixel_scale.y);
    const vec2 mask = SampleTop(SecondTexture(draw), place).xy;
    bool shown = !(constants.constants[8] >= mask.x) && !(constants.constants[9] <= mask.x);
    float fade = 1.0;
    if (shown) {
        const float fade_scale = constants.constants[10];
        const float fade_offset = constants.constants[11];
        if (fade_scale != 0.0) {
            fade = clamp(fade_scale * mask.y + fade_offset, 0.0, 1.0);
            shown = !(0.0 == fade);
        } else {
            shown = !(fade_offset > mask.y);
        }
    }
    const vec4 sprite = Sprite(draw, constants, attr0, attr1.xy, XBits);
    if (!shown) {
        discard;
    }
    color0 = ExportUnpack(ExportPack(Premultiply(sprite.rgb, sprite.a * fade)));
}
