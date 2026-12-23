// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's particle pixel program 0x1bef6a0, a mesh particle's surfaces: dithered by its alpha
// and punched through by its colour map's alpha.
#version 460
#extension GL_EXT_demote_to_helper_invocation : require
#extension GL_GOOGLE_include_directive : require

#include "dither.glsl"
#include "particle_surface.glsl"
#include "helper_branches.glsl"

// The normal map's texture coordinates; the vertex colour; the normal, and the red layer value in
// w; the green and blue layer values and the alpha.
layout(location = 0) in vec4 attr0;
layout(location = 1) in vec4 attr1;
layout(location = 2) in vec4 attr2;
layout(location = 3) in vec4 attr3;

void main() {
    ParticleDraw draw = Draw();
    // The pixel stays where its alpha reaches the game's dither noise.
    if (DitherNoise(GamePosition(draw), 1.0 - gl_FragCoord.z) > attr3.z) {
        demote;
    }
    if (HelpersOnly()) {
        return;
    }
    ParticleMaterial material = Material();
    const vec2 mesh_place = MeshPlaceAt(material, NormalPlace(material, attr0.xy));
    const vec4 color =
        SampleMap(material, ColorMap, MapPlace(material, ColorTransform, mesh_place));
    if (material.pixel_constants[PunchThrough] > color.a) {
        demote;
    }
    if (HelpersOnly()) {
        return;
    }
    const vec4 mask =
        SampleMap(material, MaskMap, MapPlace(material, MaskTransform, mesh_place));
    // Back faces turn the normal by its sign bits.
    const uvec3 turn = uvec3(gl_FrontFacing ? 0u : 0x80000000u);
    const vec2 packed_normal =
        PackNormal(uintBitsToFloat(floatBitsToUint(attr2.xyz) ^ turn));
    const float red = HalfOverlay(material.pixel_constants[ColorScale] * color.r, attr1.x,
                                  attr2.w);
    const float green =
        HalfOverlay(material.pixel_constants[ColorScale + 1u], attr1.y * color.g, attr3.x);
    const float blue =
        HalfOverlay(material.pixel_constants[ColorScale + 2u], attr1.z * color.b, attr3.y);
    const vec4 values = MaterialConstants(material, Values) * mask;

    WriteSurface(vec3(red, green, blue), packed_normal, values);
}
