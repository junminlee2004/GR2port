// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The normals and the light of the game's lit sprite and model pixel programs. Include
// particle_combiner.glsl and particle_lit.glsl first.

// The dot product of the directional light's direction and the normal n.
F16 float DirectionalDot(F16 vec3 n) {
    LightConstants light = LightConstants(light_address);
    return light.words[6] * n.z + (light.words[5] * n.y + light.words[4] * n.x);
}

// The sprite's normal: x and y from -1 to 1 and blue from the layer c_gpufxUsed.x's bit 21 picks
// (7 for the vertex's x and y and no blue), turned by the angle; its z is 1 less the blue's and the
// turned x and y's squares.
F16 vec3 SpriteNormal(ParticleDraw draw, Layers layers, vec2 vertex_normal, float angle) {
    F16 vec3 map = vec3(vertex_normal, 0.0);
    const uint normal_layer = bitfieldExtract(draw.gpufx_used[0], 21, 3);
    if (normal_layer < 7u) {
        const F16 vec4 normal_map = LayerAt(layers, normal_layer).color;
        map = vec3(2.0 * normal_map.rg + -1.0, normal_map.b);
    }
    const F16 float cosine = sin(
        6.283185307 *
        fract(fma(angle, uintBitsToFloat(0x3e22f983u), uintBitsToFloat(0x3e7ffe10u))));
    const F16 float sine = sin(6.283185307 * fract(uintBitsToFloat(0x3e22f983u) * angle));
    const F16 float x = fma(map.x, cosine, sine * -map.y);
    const F16 float y = fma(cosine, map.y, map.x * sine);
    const F16 float xy = fma(y, y, x * x);
    const F16 float z = 1.0 - fma(map.z, map.z, xy);
    const F16 float inverse = 1.0 / sqrt(fma(z, z, xy));
    return vec3(-x * inverse, inverse * y, inverse * z);
}

// The diffuse light of a sprite's point lights: each light's direction turned into the sprite's
// frame by the rows, its colour (shifted as the shift asks) times what is left of it past its
// fade, times the light's side of the normal n over pi.
F16 vec3 SpritePointLights(LightConstants light, uint first, vec3 view_position, F16 vec3 n,
                            F16 vec3 row0, F16 vec3 row1, F16 vec3 row2, F16 vec3 diffuse,
                            vec2 shift) {
    const uint count = floatBitsToUint(light.words[12]);
    const uint entries = CellEntries();
    for (uint k = 0u; k < min(count, entries); k++) {
        const uint index = CellLight(first, k, entries);
        if (index == 0xffffffffu) {
            break;
        }
        const PointLight point = ReadPointLight(index);
        const vec3 to_light = point.position - view_position;
        const float distance_squared =
            to_light.z * to_light.z + (to_light.y * to_light.y + to_light.x * to_light.x);
        const F16 vec3 l = (1.0 / sqrt(distance_squared)) * to_light;
        const F16 vec3 turned = vec3(row0.z * l.z + (row0.y * l.y + row0.x * l.x),
                                 row1.z * l.z + (row1.y * l.y + row1.x * l.x),
                                 row2.z * l.z + (row2.y * l.y + row2.x * l.x));
        const F16 float faded = PointLightFaded(point, sqrt(distance_squared));
        const F16 float facing = max(0.0, -(turned.z * n.z + (turned.y * n.y + n.x * turned.x)));
        const F16 float lit = 0.318309873 * (facing * -faded + facing);
        diffuse = lit * PointLightColor(point, shift) + diffuse;
    }
    return diffuse;
}

// The directional light, by its DirectionalDot, and the point lights at the place on the sprite's
// normal n.
F16 vec3 SpriteLight(ParticleDraw draw, vec2 place, vec3 view_position, F16 vec3 n,
                      F16 float n_dot_l, vec2 shift) {
    LightConstants light = LightConstants(light_address);
    // c_projMat's first three rows turn the point lights' directions into the sprite's frame.
    return SpritePointLights(light, LightCellFirst(light, place), view_position, n,
                             vec3(draw.constants[16], draw.constants[17], draw.constants[18]),
                             vec3(draw.constants[20], draw.constants[21], draw.constants[22]),
                             vec3(draw.constants[24], draw.constants[25], draw.constants[26]),
                             DirectionalDiffuse(light, n_dot_l, shift), shift);
}

// The model's view normal, or where c_gpufxUsed.x's bit 21 picks a layer (below 7), the layer from
// -1 to 1 through the tangent frame, negated.
F16 vec3 ModelNormal(ParticleDraw draw, Layers layers, F16 vec3 normal, F16 vec3 tangent,
                      float tangent_w) {
    F16 vec3 surface = normal;
    const uint normal_layer = bitfieldExtract(draw.gpufx_used[0], 21, 3);
    if (normal_layer < 7u) {
        const F16 vec3 map = 2.0 * LayerAt(layers, normal_layer).color.rgb + -1.0;
        const F16 vec3 bitangent = vec3(tangent.y * -normal.z + normal.y * tangent.z,
                                    tangent.z * -normal.x + normal.z * tangent.x,
                                    tangent.x * -normal.y + normal.x * tangent.y) *
                               Handedness(tangent_w);
        surface = -(map.z * normal + (map.y * bitangent + tangent * map.x));
    }
    return (1.0 / sqrt(surface.z * surface.z + (surface.y * surface.y + surface.x * surface.x))) *
           surface;
}

// The diffuse light of a model's point lights: each light's colour (shifted as the shift asks)
// times what is left of it past its fade, times the light's side of the view normal n over pi.
F16 vec3 ModelPointLights(LightConstants light, uint first, vec3 view_position, F16 vec3 n,
                           F16 vec3 diffuse, vec2 shift) {
    const uint count = floatBitsToUint(light.words[12]);
    const uint entries = CellEntries();
    for (uint k = 0u; k < min(count, entries); k++) {
        const uint index = CellLight(first, k, entries);
        if (index == 0xffffffffu) {
            break;
        }
        const PointLight point = ReadPointLight(index);
        const vec3 to_light = point.position - view_position;
        const float distance_squared =
            to_light.z * to_light.z + (to_light.y * to_light.y + to_light.x * to_light.x);
        const F16 float faded = PointLightFaded(point, sqrt(distance_squared));
        const F16 float facing =
            max(0.0, (1.0 / sqrt(distance_squared)) *
                         (to_light.z * n.z + (to_light.y * n.y + n.x * to_light.x)));
        const F16 float lit = 0.318309873 * (facing * -faded + facing);
        diffuse = lit * PointLightColor(point, shift) + diffuse;
    }
    return diffuse;
}

// The directional light, by its DirectionalDot, and the point lights at the place on the model's
// normal n.
F16 vec3 ModelLight(vec2 place, vec3 view_position, F16 vec3 n, F16 float n_dot_l,
                     vec2 shift) {
    LightConstants light = LightConstants(light_address);
    return ModelPointLights(light, LightCellFirst(light, place), view_position, n,
                            DirectionalDiffuse(light, -n_dot_l, shift), shift);
}
