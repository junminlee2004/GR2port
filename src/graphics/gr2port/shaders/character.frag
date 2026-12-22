// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_EXT_demote_to_helper_invocation : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_texture_shadow_lod : require
#extension GL_GOOGLE_include_directive : require
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_ballot : require
#extension GL_KHR_shader_subgroup_vote : require

#include "catcher.glsl"
#include "scene.glsl"
#include "point_lights.glsl"

#include "texture_slots.glsl"
layout(set = 0, binding = 0) uniform texture2D textures[];
layout(set = 0, binding = 1) uniform sampler texture_sampler;
layout(set = 0, binding = 2) uniform sampler clamp_sampler;
layout(set = 1, binding = 0) uniform sampler2DArrayShadow shadow_map;
layout(set = 1, binding = 2) uniform sampler2DShadow last_shadow_map;
layout(set = 2, binding = 0) uniform texture2D self_translucent_color;
layout(set = 2, binding = 1) uniform texture2D self_translucent_depth;

layout(push_constant) uniform Constants {
    Draws scene_draws;
    Characters scene_characters;
    Decals scene_decals;
    Light light;
    vec2 target_inverse;
    PointLights lights;
    LightGrid grid;
    // 1 for the bloom's glow draws, category 9, and 2 where the bloom keeps the characters' light
    // apart for Motion Warp (bloom_blur.frag).
    uint glow_pass;
    CATCHER_PUSH
};

// One character's record.
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer CharacterRecord {
    Character character;
};

layout(location = 0) in vec3 view_position;
layout(location = 1) in vec4 normal;
layout(location = 2) in vec4 tangent;
layout(location = 3) in vec2 texcoord;
layout(location = 4) in vec2 decal_texcoord;
layout(location = 5) in vec2 model_xy;
layout(location = 6) in vec4 vertex_color;
layout(location = 7) flat in uint draw_index;
// character.vert's: the draw's material, texture, decal and vertex colour element.
layout(location = 10) flat in uvec4 draw_words;

layout(location = 0) out vec4 color;

// With it set, a branch whose pixels are all helpers after a demote returns there: AMD's
// proprietary compiler runs the rest of such a branch with no lane on, and the GPU hangs in it.
layout(constant_id = 0) const bool EndHelperBranches = false;

// A vote, whose test AMD's proprietary compiler makes in scalar code, which runs with no lane on.
bool HelpersOnly() {
    return EndHelperBranches && subgroupAll(helperInvocationEXT());
}

const vec2 FirstCascadeTaps[9] = vec2[9](vec2(6.7226e-4, 7.6843e-4), vec2(3.3259e-4, 3.0164e-4),
                                         vec2(-2.7996e-4, 8.6433e-4), vec2(-2.1857e-4, 1.2991e-4),
                                         vec2(-6.9220e-4, 4.6003e-4), vec2(-1.0455e-3, 3.3551e-6),
                                         vec2(-2.2026e-4, -6.5124e-4), vec2(2.0574e-4, -2.6155e-4),
                                         vec2(7.5692e-4, -8.9779e-5));
const vec2 SecondCascadeTaps[4] = vec2[4](vec2(1.3e-4, 3.64e-4), vec2(3.56e-4, 1.01e-4),
                                          vec2(-2.24e-4, 7.96e-5), vec2(2.02e-4, -4.23e-4));

#ifdef SPEEDUPS
// The light block's values the pixels read, which main loads before the turns: a load inside a
// turn runs for every wave, while the driver makes one ahead of them all once for the draw. The
// cascade then picks among matrices already loaded.
mat4 g_shadow_projection[Cascades];
struct LightValues {
    vec4 inverse_projection;
    vec4 split_depths;
    vec4 sh[7];
    vec2 scene_size;
    uint point_lights;
};
LightValues g_light;

mat4 ShadowProjection(uint cascade) {
    return cascade == 0u   ? g_shadow_projection[0]
           : cascade == 1u ? g_shadow_projection[1]
                           : g_shadow_projection[2];
}
#define LIGHT g_light
#define SHADOW_PROJECTION(cascade) ShadowProjection(cascade)
#else
#define LIGHT light
#define SHADOW_PROJECTION(cascade) light.shadow_projection[cascade]
#endif

vec4 Sample(uint handle, vec2 uv) {
    return texture(sampler2D(textures[nonuniformEXT(handle & TextureSlotMask)], texture_sampler),
                   uv);
}

// A tap reads level 0 by name: pixels take the branches around it apart, where implicit
// derivatives are undefined, and with them Intel's Windows driver loses the device.
float CascadeTap(uint cascade, vec3 coord, vec2 offset) {
    if (cascade == 2u) {
        return textureLod(last_shadow_map, vec3(coord.xy + offset, coord.z), 0.0);
    }
    return textureLod(shadow_map, vec4(coord.xy + offset, float(cascade), coord.z), 0.0);
}

// How much of the key light reaches the point: nine taps in the first cascade, four in the second
// and one in the last.
float KeyShadow() {
    const float depth = -view_position.z;
    const uint cascade = depth < LIGHT.split_depths.y ? 0u : depth < LIGHT.split_depths.z ? 1u : 2u;
    const vec4 clip = SHADOW_PROJECTION(cascade) * vec4(view_position, 1.0);
    const vec3 coord = clip.xyz / clip.w;
    if (cascade == 2u) {
        return CascadeTap(cascade, coord, vec2(0.0));
    }
    float sum = 0.0;
    if (cascade == 0u) {
        for (uint i = 0u; i < 9u; i++) {
            sum += CascadeTap(cascade, coord, FirstCascadeTaps[i]);
        }
        return sum / 9.0;
    }
    for (uint i = 0u; i < 4u; i++) {
        sum += CascadeTap(cascade, coord, SecondCascadeTaps[i]);
    }
    return 0.25 * sum;
}

// The share past a soft edge, by the game's smooth curve.
float SoftStep(float start, float end, float value) {
    const float t = clamp((value - start) / (end - start), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// The ambient light on a world-space normal: spherical harmonics in the game's seven constants.
vec3 AmbientOn(vec3 n) {
    const vec4 linear = vec4(n, 1.0);
    const vec4 quadratic = vec4(n.x * n.y, n.y * n.z, n.z * n.z, n.x * n.z);
    return vec3(dot(LIGHT.sh[0], linear), dot(LIGHT.sh[1], linear), dot(LIGHT.sh[2], linear)) +
           vec3(dot(LIGHT.sh[3], quadratic), dot(LIGHT.sh[4], quadratic),
                dot(LIGHT.sh[5], quadratic)) +
           LIGHT.sh[6].rgb * (n.x * n.x - n.y * n.y);
}

// The game's G2_CH_Main pixel programs, in the order they run: bands of the toon light, ambient
// light, point lights, camera light, reflection, detail, highlight, rim, self-translucency.
void Shade(uvec4 words, vec2 decal_dx, vec2 decal_dy) {
    CharacterRecord record =
        CharacterRecord(AddressAt(Address(scene_characters), words.x - 1u, CharacterBytes));
    const uint color_handle = words.y;
    // Values of the record that lie together load together: on the Adreno 740 a load of four words
    // takes no longer than one of a word, and the pixels wait for each.
    const uvec4 maps =
        uvec4(record.character.normal_map, record.character.reflection, record.character.detail,
              floatBitsToUint(record.character.glow));
    const uvec4 detail_words =
        uvec4(floatBitsToUint(vec3(record.character.detail_blend, record.character.detail_repeat,
                                   record.character.detail_mask)),
              record.character.alpha_step);
    const vec3 details = uintBitsToFloat(detail_words.xyz);
    const uint normal_handle = maps.x;
    const vec2 uv = texcoord;
    const vec4 color_map = Sample(color_handle, uv);
    float mask = color_map.a;
    if (detail_words.w != 0u) {
        const vec2 height_uv =
            record.character.normal_offset + record.character.normal_repeat * uv;
        const float height = pow(abs(Sample(normal_handle, height_uv).a), 2.2);
        if (record.character.alpha_reference >= height * mask) {
            demote;
        }
        mask = 1.0;
    }
    // A screen door fades instances in, each with its own pattern.
    const vec2 punch = record.character.punch_through;
    const float seed =
        256.0 * punch.x * (0.0771356 * gl_FragCoord.x + 0.00888381 * gl_FragCoord.y) + 1e-7;
    if (punch.y < fract(fract(abs(123456792.0 / seed)) * abs(seed))) {
        demote;
    }
    if (HelpersOnly()) {
        return;
    }

    const vec3 detail = Sample(maps.z, details.y * uv).rgb;
    const float detail_value = (detail.r + detail.g + detail.b) / 3.0;
    const float detail_mask = max(1.0 - details.z * detail_value, 0.0);
    const float shadow = KeyShadow();

    // The normal map's strength follows the detail map.
    const float strength =
        record.character.detail_border * (100.0 * detail_value - 50.0) + 1.0;
    // A material without a normal map holds a constant texture.
    vec4 normal_texel = vec4(128.0 / 255.0, 128.0 / 255.0, 1.0, 1.0);
    if (normal_handle != 0u) {
        normal_texel = Sample(normal_handle, uv);
    }
    const float roughness_map = normal_texel.a * vertex_color.x;
    const vec3 surface_normal = normalize(
        vec3(strength * (2.0 * normal_texel.rg - 1.0), normal_texel.b));
    const vec3 t = normalize(tangent.xyz);
    const vec3 base_normal = normalize(normal.xyz);
    const vec3 b = cross(base_normal, t) * sign(tangent.w);
    const vec3 n = normalize(t * surface_normal.x + b * surface_normal.y +
                             base_normal * surface_normal.z);

    // Bands of the toon light, over half Lambert.
    const vec3 travel = record.character.light_direction.xyz;
    const float half_lambert = 0.5 - 0.5 * dot(travel, n);
    const float facing = max(n.z, 0.0);
    const float facing8 = pow(facing, 8.0);
    const float highlight_center = 1.0 + record.character.highlight_fresnel * facing8 -
                                   (1.0 - record.character.highlight_border) * roughness_map;
    const float highlight_soft =
        max(record.character.highlight_smooth * roughness_map, 1e-4);
    const float highlight = SoftStep(highlight_center - highlight_soft,
                                     highlight_center + highlight_soft, half_lambert);
    const float diffuse =
        SoftStep(record.character.diffuse_border - record.character.diffuse_smooth,
                 record.character.diffuse_border + record.character.diffuse_smooth,
                 half_lambert);
    const float darkened = record.character.mask_density * (1.0 - shadow);
    const vec3 ambient_color = record.character.ambient_color.rgb;
    const vec3 tone = mix(mix(record.character.diffuse_color.rgb, ambient_color, darkened),
                          mix(record.character.highlight_color.rgb, ambient_color, darkened),
                          highlight);
    const vec3 light_color = record.character.light_color.rgb;
    const float light_scale = record.character.light_color.a;
    const vec3 lit_tone = light_color * tone;
    const vec3 line = mix(0.5 * (ambient_color + lit_tone), ambient_color * (0.89 - 0.39 * shadow),
                          record.character.diffuse_line);
    const vec3 toon = mix(mix(lit_tone, line, min(2.0 - 2.0 * diffuse, 1.0)), ambient_color,
                          2.0 * max(0.5 - diffuse, 0.0));

    // The surface colour, drawn to the gradation where the vertex colour's z is low, with its
    // decal. A material without a decal file holds a white constant texture.
    const vec4 gradation = record.character.gradation_color;
    vec3 albedo = mix(color_map.rgb * record.character.color_scale.rgb, gradation.rgb,
                      gradation.a * Less(1.0, vertex_color.z));
    vec4 decal = vec4(1.0);
    const uint decal_index = words.z;
    if (decal_index != 0u) {
        const uint handle = scene_decals.decals[decal_index - 1u].texture;
        decal = textureGrad(
            sampler2D(textures[nonuniformEXT(handle & TextureSlotMask)], clamp_sampler),
            decal_texcoord, decal_dx, decal_dy);
    }
    albedo *= mix(vec3(1.0), mix(decal.rgb, gradation.rgb, gradation.a), decal.a * mask);

    // In shadow, the shadow colour carries a share of the surface's colour.
    const vec3 shadow_color = record.character.shadow_color.rgb;
    const vec3 in_shadow =
        shadow_color * (1.0 + record.character.shadow_gradation * (albedo - 1.0));
    const float lit_share = SoftStep(
        clamp(record.character.shadow_border - record.character.shadow_smooth, 0.0,
              1.0),
        record.character.shadow_border + record.character.shadow_smooth,
        half_lambert + record.character.shadow_fresnel * n.z * n.z);
    vec3 result = light_scale * mix(in_shadow, albedo * toon, lit_share);
    const vec4 ambient_rim = vec4(record.character.ibl_blend, record.character.vertex_shadow,
                                  record.character.rim_lighting, record.character.rim_intensity);
    result += ambient_rim.x * albedo *
              AmbientOn(normalize(mat3(record.character.view_inverse) * n));

    // Point lights from the pixel's cell of the grid: each wraps round the surface as the camera's
    // light does and fades over the end of its range, less where the key light is shadowed or
    // faces away.
    if (LIGHT.point_lights > 0u) {
        const uint entries = grid.light_indices[0];
        const uint first =
            GridCellFirst(gl_FragCoord.xy * abs(target_inverse), -view_position.z,
                          1.0 / (LIGHT.inverse_projection.w - LIGHT.inverse_projection.z), entries);
        const float key_lit = max(-dot(travel, n), 0.0) * shadow;
        const float key_reach = 1.0 + record.character.shadow_influence * (key_lit - 1.0);
        const float scale = record.character.light_intensity_scale * key_reach;
        for (uint i = 0u; i < min(LIGHT.point_lights, entries); i++) {
            const uint light_index = grid.light_indices[first + i];
            // ~0 ends the cell's list; an index past the lights ends it too.
            if (light_index >= MaxPointLights) {
                break;
            }
            const PointLight point = lights.point_lights[light_index];
            const vec3 offset = point.position - view_position;
            const float reach = length(offset);
            const float wrap =
                clamp(3.3333333 * (dot(offset, n) / reach + 1.0) - 2.3333333, 0.0, 1.0);
            result += scale * wrap * wrap * (3.0 - 2.0 * wrap) * PointFade(point, reach) *
                      point.color * albedo;
        }
    }

    // The camera's light.
    const float distance_to_eye = length(view_position);
    const vec3 to_eye = -view_position / distance_to_eye;
    const float camera_wrap = clamp(3.3333333 * (dot(n, to_eye) + 1.0) - 2.3333333, 0.0, 1.0);
    const float camera_reach =
        min(max(distance_to_eye - record.character.camera_light_inner, 0.0) /
                (record.character.camera_light_outer -
                 record.character.camera_light_inner),
            1.0);
    const float camera_share =
        camera_wrap * camera_wrap * (3.0 - 2.0 * camera_wrap) *
        (1.0 - pow(abs(camera_reach), record.character.camera_light_attenuation));
    const float camera_facing =
        record.character.camera_light_directivity * (max(dot(travel, to_eye), 0.0) - 1.0) +
        1.0;
    result +=
        camera_facing * camera_share * record.character.camera_light_color.rgb * albedo;
    result = max(result, vec3(0.0));

    // The reflection map, on the model or on the screen.
    const vec3 reflected =
        vec3(record.character.reflection_blend, record.character.reflection_repeat,
             record.character.reflection_distortion);
    const ivec3 rim_mode =
        ivec3(floatBitsToInt(vec2(record.character.rim_smooth, record.character.rim_border)),
              record.character.reflection_mode);
    const vec2 rim_edge = intBitsToFloat(rim_mode.xy);
    const vec2 distortion = reflected.z * n.xy;
    const int reflection_mode = rim_mode.z;
    const float repeat = reflected.y;
    const vec2 reflection_uv =
        reflection_mode == 0
            ? record.character.reflection_offset + repeat * (model_xy + distortion)
            : repeat * (distortion + gl_FragCoord.xy * target_inverse);
    // A material without a reflection map holds a black constant texture.
    const uint reflection_map = maps.y;
    const vec3 reflection =
        reflection_map != 0u ? Sample(reflection_map, reflection_uv).rgb : vec3(0.0);
    const float reflection_share = light_scale * reflected.x * mask * detail_mask;
    if (reflection_mode == 1) {
        result += reflection_share * (2.0 * reflection * result - result);
    } else {
        result += reflection_share * reflection;
    }

    // The detail map overlays the colour, less so in the light.
    result += details.x * vertex_color.w * (1.0 - 0.5 * diffuse) *
              (2.0 * detail * result - result);

    // The highlight and the rim.
    const float half_z = normalize(n - travel).z;
    const float highlight_value =
        pow(max(half_z, 0.0), 40.0) -
        2.0 * record.character.specular_fresnel * pow(facing8, 4.0);
    const float specular = SoftStep(
        record.character.specular_border - record.character.specular_smooth,
        record.character.specular_border + record.character.specular_smooth,
        highlight_value);
    const vec3 specular_color = record.character.specular_color.rgb * diffuse;
    result += min(result, specular_color) * diffuse * specular * detail_mask * vertex_color.x;
    const float rim_light = min(ambient_rim.z * max(travel.z, 0.0), 1.0) * normal.w;
    const float rim =
        SoftStep(rim_edge.y - rim_edge.x, rim_edge.y + rim_edge.x,
                 rim_light * max(1.0 - n.z, 0.0));
    result += (1.8 * result + 0.2) * light_color * ambient_rim.w * rim;
    if (words.w != 0u) {
        result = mix(shadow_color * ambient_rim.y, result, vertex_color.y);
    }

    // The colour or alpha of a glow. The alpha is the colour map's, which picks the bloom blur's
    // kernel in a glow draw.
    const uint bloom_mode = record.character.bloom_fresnel_mode;
    float glow_alpha = mask;
    if (bloom_mode != 0u) {
        const float glow = SoftStep(
            record.character.bloom_fresnel_border -
                record.character.bloom_fresnel_smooth,
            record.character.bloom_fresnel_border +
                record.character.bloom_fresnel_smooth,
            1.0 - n.z * n.z);
        if (bloom_mode == 1u) {
            result *= glow;
        } else {
            glow_alpha *= glow;
        }
    }

    // What SelfTranslucent drew shows through the skin, by how much skin lies over it.
    const float translucency = record.character.self_translucency;
    if (translucency > 0.0) {
        // It drew the frame's size, and a glow draw's target is smaller.
        const vec2 size = LIGHT.scene_size;
        const ivec2 pixel = ivec2(gl_FragCoord.xy * abs(target_inverse) * size);
        const vec3 inside =
            record.character.self_translucency_scale *
            texelFetch(sampler2D(self_translucent_color, clamp_sampler), pixel, 0).rgb;
        // Its reverse depth as the game's depth, then as a distance.
        const float game_depth =
            1.0 - texelFetch(sampler2D(self_translucent_depth, clamp_sampler), pixel, 0).r;
        const vec2 inverse_z = record.character.inverse_z;
        const float inside_distance = 1.0 / (inverse_z.y + inverse_z.x * (2.0 * game_depth - 1.0));
        const float start = smoothstep(
            0.0, 1.0, inside_distance / record.character.self_translucency_start);
        const float skin = smoothstep(0.0, 1.0,
                                      (inside_distance + view_position.z) / start /
                                          record.character.self_translucency_depth);
        const float share =
            translucency * pow(max(n.z, 0.0), record.character.self_translucency_power) *
            clamp(1.0 + record.character.self_translucency_offset - skin, 0.0, 1.0);
        result = record.character.self_translucency_mode != 0u ? result + share * inside
                                                                      : mix(result, inside, share);
    }
    color = vec4(result, 0.0);
    // A glow draw takes the game's blend constant.
    if (glow_pass != 0u) {
        color = vec4(result * uintBitsToFloat(maps.w), glow_alpha);
        // The sign marks the texel as the characters' (bloom_extract.frag's ListLeast).
        if (glow_pass == 2u) {
            color.a = -max(glow_alpha, 1.0 / 16384.0);
        }
    }
}

// A wave can hold the pixels of several draws. It shades one draw's pixels at a time, so the draw's
// constants and textures load once for the wave, into scalar registers. It takes at most one turn a
// lane, whatever the driver makes of the turns: a lane no turn reached shades its own draw, without
// the experimental speedups.
void main() {
    // Taken before the turns, where every pixel of each quad runs.
    const vec2 decal_dx = dFdx(decal_texcoord);
    const vec2 decal_dy = dFdy(decal_texcoord);
#ifdef SPEEDUPS
    g_shadow_projection = light.shadow_projection;
    g_light.inverse_projection = light.inverse_projection;
    g_light.split_depths = light.split_depths;
    g_light.sh = light.sh;
    g_light.scene_size = light.scene_size;
    g_light.point_lights = light.point_lights;
#endif
    for (uint turn = 0u; turn < gl_SubgroupSize; turn++) {
        const uint draw = subgroupBroadcastFirst(draw_index);
        const uvec4 words = subgroupBroadcastFirst(draw_words);
        if (draw == draw_index) {
            Shade(words, decal_dx, decal_dy);
            return;
        }
    }
    CatcherCountLanes(CountCharacterTurns)
#ifndef SPEEDUPS
    // No lane should come here (world_surface.glsl's main says what the copy costs).
    Shade(draw_words, decal_dx, decal_dy);
#endif
}
