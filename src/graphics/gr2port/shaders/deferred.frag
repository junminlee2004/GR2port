// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_EXT_control_flow_attributes : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_texture_shadow_lod : require
#extension GL_GOOGLE_include_directive : require

#include "scene.glsl"
#include "point_lights.glsl"
#include "frame_texel.glsl"

#include "texture_slots.glsl"
layout(set = 0, binding = 0) uniform textureCube cubes[];
layout(set = 0, binding = 2) uniform sampler clamp_sampler;
layout(set = 1, binding = 0) uniform sampler2DArrayShadow shadow_map;
layout(set = 1, binding = 1) uniform sampler2DArray shadow_depth;
layout(set = 1, binding = 2) uniform sampler2DShadow last_shadow_map;
layout(set = 1, binding = 3) uniform sampler2D last_shadow_depth;
layout(set = 2, binding = 0) uniform sampler2D scene_depth;
layout(set = 2, binding = 1) uniform sampler2D surface_albedo;
layout(set = 2, binding = 2) uniform sampler2D surface_normal;
layout(set = 2, binding = 3) uniform sampler2D surface_material;
layout(set = 2, binding = 4) uniform sampler2D world_lines;
layout(set = 2, binding = 5) uniform sampler2D occlusion;
layout(set = 2, binding = 6) uniform sampler2D traced_shadow;

layout(push_constant) uniform Constants {
    Light light;
    PointLights lights;
    LightGrid grid;
#ifdef SPEEDUPS
    // What shows where no surface lies, with 0 in alpha.
    vec4 background;
#endif
};

layout(location = 0) out vec4 color;

const float Pi = 3.14159265;
const vec3 LumaWeights = vec3(0.299, 0.587, 0.114);
const float ShadowFadeRange = 0.1;
// The distance the depth under a surface is read behind it, in the first cascade and the others.
const float ThicknessOffsets[2] = float[2](0.012, 0.08);
const float TranslucencyRange = 1.2;
const float AmbientTranslucency = 2.0;
// The ambient occlusion fades out from this distance, over the inverse of the range.
const float OcclusionStart = 100.0;
const float OcclusionRange = 1.0 / 60.0;

#ifdef SPEEDUPS
// The values of the light block that branches read where pixels go apart, which main loads before
// any test: a load in such a branch waits there for memory, while the driver makes one ahead of
// them all once for the draw.
mat4 g_shadow_projection[Cascades];
mat4 g_inverse_shadow_projection[Cascades];
uint g_irradiance[2];
float g_ibl_blend;

uint g_grid_entries;
// The grid's first value again, as memory the program only reads: the driver makes such a load
// once for the draw.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer GridHeader {
    uint entries;
};

// A cascade's branch takes a place through its own matrix, which the draw holds in constants: a
// matrix picked by the cascade is sixteen values that each go through two choices.
vec4 ByCascade(uint cascade, mat4 projections[Cascades], vec4 place) {
    if (cascade == 2u) {
        return projections[2] * place;
    }
    return cascade == 1u ? projections[1] * place : projections[0] * place;
}
#define TO_SHADOW(cascade, place) ByCascade(cascade, g_shadow_projection, place)
#define FROM_SHADOW(cascade, place) ByCascade(cascade, g_inverse_shadow_projection, place)
#define GRID_ENTRIES g_grid_entries
#define IRRADIANCE g_irradiance
#define IBL_BLEND g_ibl_blend
#define BACKGROUND_LOD background_lod

// Past the sky's test every pixel is in a branch, so main copies the block's other values the
// pixels read before that test too.
struct LightValues {
    mat4 view_to_sky;
    vec4 inverse_projection;
    vec4 split_depths;
    vec4 light_color;
    vec4 light_direction;
    vec4 occluder_direction;
    vec4 gradation_high;
    vec4 gradation_middle;
    vec4 gradation_low;
    vec4 contour_color;
    vec2 specular_fade;
    float shadow_fade_start;
    float ibl_intensity;
    float contour_blend;
    float contour_distant_blend;
    float contour_start;
    float contour_range;
    float gradation_start;
    float gradation_range;
    float background_start;
    float background_range;
    float background_intensity;
    float hatching_intensity;
    float toning;
    float occluder_intensity;
    float occluder_penumbra;
    float occluder_range;
    uint occluders;
    uint radiance[2];
    uint point_lights;
    float shadow_influence;
    uint shadow_trace;
    uint fine_shadows;
    float occluder_end;
    vec2 scene_size;
    float jitter[2];
};
LightValues g_light;
#define LIGHT g_light
#ifdef USUAL
// The first occluders' spheres, which the draw loads once.
const uint HeldOccluders = 4u;
vec4 g_occluders[HeldOccluders];
#endif
#else
#define LIGHT light
#define TO_SHADOW(cascade, place) (light.shadow_projection[cascade] * (place))
#define FROM_SHADOW(cascade, place) (light.inverse_shadow_projection[cascade] * (place))
#define GRID_ENTRIES grid.light_indices[0]
#define IRRADIANCE light.irradiance
#define IBL_BLEND light.ibl_blend
#define BACKGROUND_LOD light.background_lod
#endif

// Whether the light has a cube map in this place. A usual frame's has the first of each pair, and
// with no test ahead of them all reads of a pixel start together.
#ifdef USUAL
#define HAS_CUBE(map) true
#else
#define HAS_CUBE(map) ((map) != 0u)
#endif

vec3 ShadowCoord(uint cascade, vec3 position) {
    const vec4 coord = TO_SHADOW(cascade, vec4(position, 1.0));
    return coord.xyz / coord.w;
}

// A tap reads level 0 by name: pixels take the branches around it apart, where implicit
// derivatives are undefined, and with them Intel's Windows driver loses the device.
float ShadowTap(uint cascade, vec3 coord, vec2 offset) {
    if (cascade == 2u) {
        return textureLod(last_shadow_map, vec3(coord.xy + offset, coord.z), 0.0);
    }
    return textureLod(shadow_map, vec4(coord.xy + offset, float(cascade), coord.z), 0.0);
}

// How much of the key light reaches a point through a cascade's map: four taps in the first two
// cascades. The last takes one, as the game does, or four with fine_shadows: one tap leaves the
// far map's texels as steps that crawl as its warp follows the camera. Those four spread over as
// many of its texels as the first two maps' do at 4096: at the first two maps' spread they blur
// the far map's shadows into blobs, and at half of it its edges stay steps.
float Taps(uint cascade, vec3 coord) {
    if (cascade == 2u && LIGHT.fine_shadows == 0u) {
        return ShadowTap(cascade, coord, vec2(0.0));
    }
    const float spread = cascade == 2u ? 4096.0 / float(textureSize(last_shadow_map, 0).x) : 1.0;
    return 0.25 * (ShadowTap(cascade, coord, spread * vec2(1.3e-4, 3.64e-4)) +
                   ShadowTap(cascade, coord, spread * vec2(3.56e-4, 1.01e-4)) +
                   ShadowTap(cascade, coord, spread * vec2(-2.24e-4, 7.96e-5)) +
                   ShadowTap(cascade, coord, spread * vec2(2.02e-4, -4.23e-4)));
}

// With fine_shadows the next cascade takes over across this share of a cascade's depths, at its
// end: a sudden change of map shows as a line across the ground that moves with the camera.
const float CascadeBlend = 0.25;
// The taps reach this far in texture coordinates; nearer a map's edge, a point keeps its cascade.
const float TapReach = 5e-4;

float KeyShadow(uint cascade, vec3 position, float distance_to_eye) {
    const float shadow = Taps(cascade, ShadowCoord(cascade, position));
    if (LIGHT.fine_shadows == 0u || cascade == 2u) {
        return shadow;
    }
    const float start = LIGHT.split_depths[cascade];
    const float end = LIGHT.split_depths[cascade + 1u];
    const float share = 1.0 - (end - distance_to_eye) / (CascadeBlend * (end - start));
    if (share <= 0.0) {
        return shadow;
    }
    // The next map was fitted to the depths past this one's end, so it may not hold the point.
    const vec4 clip = TO_SHADOW(cascade + 1u, vec4(position, 1.0));
    const vec3 next = clip.xyz / clip.w;
    if (clip.w <= 0.0 || any(lessThan(next, vec3(TapReach, TapReach, 0.0))) ||
        any(greaterThan(next, vec3(1.0 - TapReach, 1.0 - TapReach, 1.0)))) {
        return shadow;
    }
    return mix(shadow, Taps(cascade + 1u, next), share);
}

// The distance the key light travels through the surface to reach a point.
float Thickness(uint cascade, vec3 position, vec3 normal) {
    const float offset = ThicknessOffsets[min(cascade, 1u)];
    const vec3 coord = ShadowCoord(cascade, position - offset * normal);
    const float depth = cascade == 2u
                            ? textureLod(last_shadow_depth, coord.xy, 0.0).r
                            : textureLod(shadow_depth, vec3(coord.xy, float(cascade)), 0.0).r;
    const vec4 caster = FROM_SHADOW(cascade, vec4(coord.xy, depth, 1.0));
    return length(caster.xyz / caster.w - position);
}

// The share of light that passes through a thickness: a sum of six Gaussians.
float Transmittance(float s) {
    const float s2 = -s * s;
    return 0.233 * exp(s2 / 0.0064) + 0.1 * exp(s2 / 0.0484) + 0.118 * exp(s2 / 0.187) +
           0.113 * exp(s2 / 0.567) + 0.358 * exp(s2 / 1.99) + 0.078 * exp(s2 / 7.41);
}

vec3 Irradiance(vec3 direction) {
    if (!HAS_CUBE(IRRADIANCE[0])) {
        return vec3(0.0);
    }
    const vec3 first =
        textureLod(samplerCube(cubes[IRRADIANCE[0] & TextureSlotMask], clamp_sampler), direction,
                   0.0)
            .rgb;
    return IRRADIANCE[1] == 0u
               ? first
               : mix(first,
                     textureLod(samplerCube(cubes[IRRADIANCE[1] & TextureSlotMask], clamp_sampler),
                                direction, 0.0)
                         .rgb,
                     IBL_BLEND);
}

vec3 Radiance(vec3 direction, float lod) {
    if (!HAS_CUBE(LIGHT.radiance[0])) {
        return vec3(0.0);
    }
    const vec3 first =
        textureLod(samplerCube(cubes[LIGHT.radiance[0] & TextureSlotMask], clamp_sampler),
                   direction, lod)
            .rgb;
    return LIGHT.radiance[1] == 0u
               ? first
               : mix(first,
                     textureLod(
                         samplerCube(cubes[LIGHT.radiance[1] & TextureSlotMask], clamp_sampler),
                         direction, lod)
                         .rgb,
                     IBL_BLEND);
}

// What an occluder leaves of the ambient light at a position.
float OccluderTerm(vec4 sphere, vec3 position, float strength) {
    const vec3 offset = position - sphere.xyz;
    const float along = dot(LIGHT.occluder_direction.xyz, offset);
    const float outside = Less(dot(offset, offset), sphere.w * sphere.w);
    const float clear = along > 0.0
                            ? (outside >= -0.0001 ? 1.0 : 0.0)
                            : clamp(LIGHT.occluder_penumbra / along * (along * along - outside),
                                    0.0, 1.0);
    const float blocked =
        max(0.8 - clear, 0.0) * (1.0 - min(LIGHT.occluder_range * abs(along), 1.0));
    return 1.0 - blocked * strength;
}

// What the occluders leave of the ambient light at a position. Their spheres load four at a time,
// which then shade in order.
float OccluderShade(vec3 position, float strength) {
    float shade = 1.0;
    const uint count = min(LIGHT.occluders, MaxOccluders);
    uint i = 0u;
#ifdef USUAL
    [[unroll]] for (; i < HeldOccluders; i++) {
        [[branch]] if (i < LIGHT.occluders) {
            shade *= OccluderTerm(g_occluders[i], position, strength);
        }
    }
#endif
    for (; i + 4u <= count; i += 4u) {
        const vec4 first = light.occluder_spheres[i];
        const vec4 second = light.occluder_spheres[i + 1u];
        const vec4 third = light.occluder_spheres[i + 2u];
        const vec4 fourth = light.occluder_spheres[i + 3u];
        shade *= OccluderTerm(first, position, strength);
        shade *= OccluderTerm(second, position, strength);
        shade *= OccluderTerm(third, position, strength);
        shade *= OccluderTerm(fourth, position, strength);
    }
    for (; i < count; i++) {
        shade *= OccluderTerm(light.occluder_spheres[i], position, strength);
    }
    return shade;
}

// Bands above 1 / toning: each whole step keeps only the top of its range.
vec3 Tone(vec3 c) {
    const vec3 t = c * LIGHT.toning;
    const vec3 f = fract(t);
    const vec3 f2 = f * f;
    return mix(t, t - f + f2 * f2, step(vec3(1.0), t)) / LIGHT.toning;
}

// The game's LightPass, IBL and Resolve programs in one pass.
void main() {
#ifdef SPEEDUPS
    g_shadow_projection = light.shadow_projection;
    g_inverse_shadow_projection = light.inverse_shadow_projection;
    g_irradiance = light.irradiance;
    g_ibl_blend = light.ibl_blend;
    g_grid_entries = GridHeader(grid).entries;
    const float background_lod = light.background_lod;
    g_light.view_to_sky = light.view_to_sky;
    g_light.inverse_projection = light.inverse_projection;
    g_light.split_depths = light.split_depths;
    g_light.light_color = light.light_color;
    g_light.light_direction = light.light_direction;
    g_light.occluder_direction = light.occluder_direction;
    g_light.gradation_high = light.gradation_high;
    g_light.gradation_middle = light.gradation_middle;
    g_light.gradation_low = light.gradation_low;
    g_light.contour_color = light.contour_color;
    g_light.specular_fade = light.specular_fade;
    g_light.shadow_fade_start = light.shadow_fade_start;
    g_light.ibl_intensity = light.ibl_intensity;
    g_light.contour_blend = light.contour_blend;
    g_light.contour_distant_blend = light.contour_distant_blend;
    g_light.contour_start = light.contour_start;
    g_light.contour_range = light.contour_range;
    g_light.gradation_start = light.gradation_start;
    g_light.gradation_range = light.gradation_range;
    g_light.background_start = light.background_start;
    g_light.background_range = light.background_range;
    g_light.background_intensity = light.background_intensity;
    g_light.hatching_intensity = light.hatching_intensity;
    g_light.toning = light.toning;
    g_light.occluder_intensity = light.occluder_intensity;
    g_light.occluder_penumbra = light.occluder_penumbra;
    g_light.occluder_range = light.occluder_range;
    g_light.occluders = light.occluders;
    g_light.radiance = light.radiance;
    g_light.point_lights = light.point_lights;
    g_light.shadow_influence = light.shadow_influence;
    g_light.shadow_trace = light.shadow_trace;
    g_light.fine_shadows = light.fine_shadows;
    g_light.occluder_end = light.occluder_end;
    g_light.scene_size = light.scene_size;
    g_light.jitter = light.jitter;
#ifdef USUAL
    // What a usual frame asks nothing of is left out of its program, which then holds its values in
    // few enough registers that a wave takes twice the pixels.
    g_light.radiance[1] = 0u;
    g_irradiance[1] = 0u;
    g_light.shadow_trace = 0u;
    g_light.fine_shadows = 0u;
    for (uint i = 0u; i < HeldOccluders; i++) {
        g_occluders[i] = light.occluder_spheres[i];
    }
#endif
#endif
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    const float depth = texelFetch(scene_depth, pixel, 0).r;
    if (depth <= 0.0) {
#ifdef SPEEDUPS
        // The pass does not clear its target: where the driver draws straight to the target, a
        // clear is a pass over all of it before the draw.
        color = background;
        return;
#else
        discard;
#endif
    }
    // The frame's size, in the top left of the images (DynamicResolution).
    const vec2 frame_size = LIGHT.scene_size;
    const vec2 uv = gl_FragCoord.xy / frame_size;
    // Reverse depth to the game's OpenGL depth.
    const float distance_to_eye =
        1.0 / (LIGHT.inverse_projection.z * (1.0 - 2.0 * depth) + LIGHT.inverse_projection.w);
    // The upscaler's jitter moved the surface this depth belongs to by its offset.
    const vec2 drawn = (gl_FragCoord.xy - vec2(LIGHT.jitter[0], LIGHT.jitter[1])) / frame_size;
    const vec2 ndc = vec2(2.0 * drawn.x - 1.0, 1.0 - 2.0 * drawn.y);
    const vec3 position =
        vec3(LIGHT.inverse_projection.xy * distance_to_eye * ndc, -distance_to_eye);
    // The first light of the pixel's cell of the grid, asked for beside the surface.
    uint cell = 0u;
    uint light_index = ~0u;
    [[branch]] if (LIGHT.point_lights > 0u) {
        cell = GridCellFirst(uv, distance_to_eye,
                             1.0 / (LIGHT.inverse_projection.w - LIGHT.inverse_projection.z),
                             GRID_ENTRIES);
        light_index = grid.light_indices[cell];
    }
    const vec4 albedo_hatching = texelFetch(surface_albedo, pixel, 0);
    const vec3 albedo = albedo_hatching.rgb;
    const vec2 packed_normal = texelFetch(surface_normal, pixel, 0).rg;
    const vec4 surface = texelFetch(surface_material, pixel, 0);
    const float drawn_line = texelFetch(world_lines, pixel, 0).r;
    const float translucency = surface.b;
    // What the ambient occlusion leaves of the key light, where thin surfaces lose less, and of
    // the ambient light. At the scene's size its sampler is nearest, at half size linear. A frame
    // smaller than the images holds its occlusion in their top left too.
    const vec2 image = vec2(textureSize(scene_depth, 0));
    const vec2 occlusion_image = vec2(textureSize(occlusion, 0));
    const vec2 occlusion_frame =
        occlusion_image == image ? frame_size : floor((frame_size + 1.0) * 0.5);
    const vec2 occlusion_uv =
        mix(uv,
            FrameTexel(uv * occlusion_frame, occlusion_frame, occlusion_image) / occlusion_image,
            lessThan(frame_size, image));
    const float occluded =
        textureLod(occlusion, occlusion_uv, 0.0).r *
        (1.0 - clamp((distance_to_eye - OcclusionStart) * OcclusionRange, 0.0, 1.0));
    const float key_open = 1.0 - min(occluded * max(1.0 - 4.0 * translucency, 0.0), 1.0);
    const float ambient_open = 1.0 - min(occluded, 1.0);
    // The lines and the hatching in occluded places darken or lighten by the contour colour, with
    // distance by another share.
    const float line_share = mix(
        LIGHT.contour_blend, LIGHT.contour_distant_blend,
        clamp((distance_to_eye - LIGHT.contour_start) * LIGHT.contour_range, 0.0, 1.0));
    const float key_occluded = 1.0 - key_open;
    const float hatching =
        LIGHT.hatching_intensity * key_occluded * key_occluded * (1.0 - albedo_hatching.a);
    const float line = clamp(max(drawn_line, hatching), 0.0, 1.0) * line_share;

    const float packed_squared = dot(packed_normal, packed_normal);
    const vec3 normal =
        normalize(vec3(2.0 * packed_normal * sqrt(max(1.0 - packed_squared, 0.0)),
                       1.0 - 2.0 * packed_squared));

    const uint cascade = distance_to_eye < LIGHT.split_depths.y   ? 0u
                         : distance_to_eye < LIGHT.split_depths.z ? 1u
                                                                  : 2u;
    // What a thin surface lets through of the light behind it.
    float through = 0.0;
    if (translucency > 0.0) {
        through = Transmittance(TranslucencyRange * Thickness(cascade, position, normal) *
                                (1.0 - translucency));
    }

    // Distant surfaces lose their highlights.
    const float highlight_fade =
        smoothstep(LIGHT.specular_fade.x, LIGHT.specular_fade.y, distance_to_eye);
    const float roughness = max(mix(surface.r, 0.7, highlight_fade), 1e-6);
    const float metallic = mix(surface.g, 0.3, highlight_fade);
    const float a2 = roughness * roughness;
    const vec3 to_point = normalize(position);
    const float n_dot_v = min(max(-dot(to_point, normal), 0.0), 1.0);

    // The sky's cube maps are asked for ahead of the shadow maps, so a pixel waits for both once.
    // Each part of the light works out the reflectance and the diffuse colour, and a direction to
    // the sky, in a branch of its own: held from one part to the next they take registers, which
    // leave fewer pixels at work at a time.
    const bool cube_maps = LIGHT.radiance[0] != 0u || IRRADIANCE[0] != 0u;
    const float rough = max(roughness, 0.001);
    vec3 irradiance = vec3(0.0);
    vec3 radiance = vec3(0.0);
    float n_dot_v_sky = 0.0;
    [[branch]] if (cube_maps) {
        const vec3 sky_normal = normalize(mat3(LIGHT.view_to_sky) * normal);
        const vec3 sky_ray = normalize(mat3(LIGHT.view_to_sky) * to_point);
        const float lod = clamp(6.0 + 1.15 * log2(rough), 0.0, 6.5);
        irradiance = Irradiance(sky_normal);
        radiance = Radiance(reflect(sky_ray, sky_normal), lod);
        n_dot_v_sky = min(max(-dot(sky_ray, sky_normal), 0.0), 1.0);
    }

    // The shadow maps are read only where their result shows: every use of it is multiplied by
    // n_dot_l, and past the fade it is 1 whatever the maps hold.
    const vec3 travel = LIGHT.light_direction.xyz;
    const float light_on_normal = dot(travel, normal);
    const float n_dot_l = min(max(-light_on_normal, 0.0), 1.0);
    const float shadow_fade =
        1.0 - clamp((distance_to_eye - LIGHT.shadow_fade_start) * ShadowFadeRange, 0.0, 1.0);
    const float visible = n_dot_l > 0.0 && shadow_fade > 0.0
                              ? 1.0 - shadow_fade *
                                          (1.0 - KeyShadow(cascade, position, distance_to_eye))
                              : 1.0;

    // Ambient light from the sky's cube maps.
    vec3 ambient = vec3(0.0);
    [[branch]] if (cube_maps) {
        const vec3 reflectance = albedo * metallic;
        const vec3 diffuse = albedo - reflectance;
        ambient = ambient_open * diffuse * irradiance;
        if (translucency > 0.0) {
            const vec3 sky_normal = normalize(mat3(LIGHT.view_to_sky) * normal);
            ambient += AmbientTranslucency * translucency * diffuse * Irradiance(-sky_normal);
        }
        const float inverse_rough = 1.0 - rough;
        const float a004 =
            min(inverse_rough * inverse_rough, pow(2.0, -9.28 * n_dot_v_sky)) * inverse_rough -
            0.0275 * rough + 0.0425;
        const float scale = 1.04 - 0.572 * rough - 1.04 * a004;
        const float bias = (0.022 * rough - 0.04 + 1.04 * a004) *
                           clamp(50.0 * reflectance.g, 0.0, 1.0);
        ambient += ambient_open * ambient_open * (reflectance * scale + bias) * radiance;
    }

    // Key light, where it reaches: GGX and Schlick for the highlight, Lambert for the rest.
    vec3 lit = vec3(0.0);
    if (n_dot_l * visible > 0.0) {
        const vec3 reflectance = albedo * metallic;
        const vec3 diffuse = albedo - reflectance;
        const vec3 halfway = normalize(-to_point - travel);
        const float n_dot_h = clamp(dot(normal, halfway), 0.0, 1.0);
        const float fresnel = pow(clamp(1.0 + dot(to_point, halfway), 0.0, 1.0), 5.0);
        const float d_term = n_dot_h * n_dot_h * (a2 - 1.0) + 1.0;
        const float ggx = a2 / (Pi * d_term * d_term);
        const float visibility =
            1.0 / ((n_dot_v + sqrt(a2 + (1.0 - a2) * n_dot_v * n_dot_v)) *
                   (n_dot_l + sqrt(a2 + (1.0 - a2) * n_dot_l * n_dot_l)));
        const vec3 highlight =
            key_open * (reflectance + (1.0 - reflectance) * fresnel) * ggx * visibility;
        lit = LIGHT.light_color.rgb * visible * key_open * n_dot_l * (highlight + diffuse / Pi);
    }

    // Light through thin surfaces, from behind them.
    if (translucency > 0.0) {
        const vec3 diffuse = albedo - albedo * metallic;
        lit += LIGHT.light_color.rgb * diffuse * translucency * through *
               max(0.3 + light_on_normal, 0.0);
    }

    // Point lights from the pixel's cell of the grid: the key light's terms toward each light,
    // faded over the end of its range, less where the key light is shadowed or faces away or
    // ShadowTrace shadows the pixel, and through thin surfaces toward the eye. ~0 ends the cell's
    // list; an index past the lights ends it too.
    if (light_index < MaxPointLights) {
        const float key_reach = 1.0 + LIGHT.shadow_influence * (n_dot_l * visible - 1.0);
        const float view_term = n_dot_v + sqrt(a2 + (1.0 - a2) * n_dot_v * n_dot_v);
        // ShadowTrace's screen-space shadow, which each light takes by its share.
        const float traced =
            LIGHT.shadow_trace != 0u ? texelFetch(traced_shadow, pixel, 0).x : 0.0;
        const uint cell_lights = min(LIGHT.point_lights, GRID_ENTRIES);
        uint i = 0u;
        for (; light_index < MaxPointLights;
             light_index = ++i < cell_lights ? grid.light_indices[cell + i] : ~0u) {
            const PointLight point = lights.point_lights[light_index];
            const vec3 offset = point.position - position;
            const float reach = length(offset);
            const float fade = key_reach * PointFade(point, reach) * (1.0 - point.shadow * traced);
            if (reach > point.range || fade == 0.0) {
                continue;
            }
            const vec3 toward = offset / reach;
            const float n_dot_toward = clamp(dot(normal, toward), 0.0, 1.0);
            const float behind = max(dot(toward, to_point), 0.0);
            const float passed = translucency * behind * behind;
            if (n_dot_toward == 0.0 && passed == 0.0) {
                continue;
            }
            const vec3 reflectance = albedo * metallic;
            const vec3 diffuse = albedo - reflectance;
            const vec3 middle = normalize(toward - to_point);
            const float n_dot_middle = clamp(dot(normal, middle), 0.0, 1.0);
            const float edge = pow(clamp(1.0 + dot(to_point, middle), 0.0, 1.0), 5.0);
            const float spread = 1.0 - n_dot_middle * n_dot_middle * (1.0 - a2);
            const float point_ggx = a2 / (Pi * spread * spread);
            const float point_visibility =
                1.0 / (view_term *
                       (n_dot_toward + sqrt(a2 + (1.0 - a2) * n_dot_toward * n_dot_toward)));
            const vec3 point_highlight = key_open * (reflectance + (1.0 - reflectance) * edge) *
                                         point_ggx * point_visibility;
            lit += point.color * fade *
                   (key_open * n_dot_toward * (point_highlight + diffuse / Pi) + passed * diffuse);
        }
    }
    lit = max(lit, vec3(0.0)) + 6.0 * surface.a * albedo;

    // Comic shading: the occluders' shade, bands, then the fades to the gradation and background.
    ambient *= LIGHT.ibl_intensity;
    if (distance_to_eye < LIGHT.occluder_end) {
        const float strength = LIGHT.occluder_intensity * max(1.0 - dot(lit, LumaWeights), 0.0);
        ambient *= OccluderShade(position, strength);
    }
    vec3 shaded = Tone(max(lit + ambient, vec3(0.0)));
    const float gradation_amount =
        clamp((distance_to_eye - LIGHT.gradation_start) * LIGHT.gradation_range, 0.0, 1.0);
    [[branch]] if (gradation_amount > 0.0) {
        const vec3 sky_ray = normalize(mat3(LIGHT.view_to_sky) * to_point);
        const vec3 gradation = mix(mix(LIGHT.gradation_middle.rgb, LIGHT.gradation_low.rgb,
                                       max(-sky_ray.y, 0.0)),
                                   LIGHT.gradation_high.rgb, max(sky_ray.y, 0.0));
        shaded = mix(shaded, gradation, gradation_amount);
    }
    const float background_amount =
        clamp((distance_to_eye - LIGHT.background_start) * LIGHT.background_range, 0.0, 1.0) *
        LIGHT.background_intensity;
    if (background_amount > 0.0 && HAS_CUBE(LIGHT.radiance[0])) {
        const vec3 sky_ray = normalize(mat3(LIGHT.view_to_sky) * to_point);
        const vec3 background =
            textureLod(samplerCube(cubes[LIGHT.radiance[0] & TextureSlotMask], clamp_sampler),
                       sky_ray, BACKGROUND_LOD)
                .rgb;
        shaded = mix(shaded, background, background_amount);
    }
    color = vec4(shaded * (1.0 + (2.0 * LIGHT.contour_color.rgb - 1.0) * line), 1.0);
}
