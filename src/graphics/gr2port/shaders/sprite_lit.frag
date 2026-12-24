// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel program 0x1bd4e5c, a lit sprite: as sprite_plain.frag, with the
// colour lit by the directional light and the point lights for the sprite's normal, a picked
// layer's (or the vertex's) turned by the particle's angle. With PARTICLE_FOG 0x1bc6614, as
// sprite_plain.frag's.
#version 460
#extension GL_GOOGLE_include_directive : require

#define PARTICLE_PUSH_LIGHTS
#include "particle_gpu_push.glsl"
#include "particle_combiner.glsl"
#include "particle_lit.glsl"
#include "particle_combiner_lit.glsl"
#ifdef PARTICLE_FOG
#include "particle_fog.glsl"
#endif

// sprite_plain.frag's inputs, with the particle's angle beside the distance, in y, the normal's x
// and y, where no layer gives it, in the vector, and the view position before the curve.
layout(location = 0) in F16 vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;
layout(location = 4) in vec4 attr4;
layout(location = 5) in vec4 attr5;
layout(location = 8) in vec4 attr8;
layout(location = 10) flat in vec4 attr10;
layout(location = 0) out F16 vec4 color0;

void main() {
    ParticleDraw draw = Draw();
    const vec2 position = GamePosition(draw);
    const Layers layers = CombinerLayers(draw, floatBitsToUint(attr10.y), attr2.xy, attr3.xy,
                                         attr4.xy, attr5.xy);
    const F16 vec4 combined = Combined(draw, layers);
    DiscardFaint(combined.a);
    const F16 vec3 n = SpriteNormal(draw, layers, attr2.zw, attr1.y);
    const F16 float n_dot_l = DirectionalDot(n);
    const vec2 place = FramePlace(draw, position);
    const F16 vec3 lit = SpriteLight(draw, place, attr8.xyz, n, n_dot_l, NoLightShift);
    const F16 float fade = DepthFade(draw, place, attr1.x);
    const F16 vec4 curved =
        CurvedColor(draw, (attr0.rgb * combined.rgb) * lit, attr0.a * combined.a, fade, attr2.zw,
                    attr3.z, floatBitsToUint(attr10.x));
#ifdef PARTICLE_FOG
    const F16 vec3 color = Fogged(curved.rgb, place, attr8.xyz);
#else
    const F16 vec3 color = curved.rgb;
#endif
    color0 = Premultiplied(draw, color, curved.a);
}
