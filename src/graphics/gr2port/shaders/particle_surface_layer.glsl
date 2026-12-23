// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the game's mesh particle surface programs with a layer share beside particle_surface.glsl:
// the layer's constants and colour map, the mesh's place from the normal map's, and the base
// material mixed over the layer by a weight, 1 for the base.

#include "particle_surface.glsl"

// The layer's colour scale, its colour map's offset and repeat, and its surface values with its
// emissive (WriteSurfaceMaterial).
const uint LayeredColorScale = 4u;
const uint LayeredColorTransform = 12u;
const int LayeredValues = 34;
const uint LayeredColorMap = 3u;

// The game's programs mix a colour and the surface values in different orders of operations.
float MixColor(float base, float layer, float weight) {
    return (base + -layer) * weight + layer;
}

vec4 MixValues(vec4 base, vec4 layer, float weight) {
    return -layer * weight + (base * weight + layer);
}
