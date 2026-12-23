// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

#include "common/logging/log.h"
#include "graphics/gr2port/capture_layout.h"
#include "graphics/gr2port/capture_math.h"
#include "graphics/gr2port/capture_writer.h"
#include "graphics/gr2port/dynamic_resolution.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/textures.h"
#include "graphics/gr2port/upscaler.h"
#include "graphics/gr2port/view_constants.h"

namespace Gr2Port::Capture {

namespace {

// The two heaviest records of a list that accept selects, as the frame graph picks them.
template <typename Accept>
std::pair<VAddr, VAddr> HeaviestTwo(VAddr list, s32 count, u64 bytes, u64 weight_field,
                                    Accept accept) {
    VAddr first = 0;
    VAddr second = 0;
    for (s32 i = 0; i < count; i++) {
        const VAddr record = list + i * bytes;
        if (!accept(record)) {
            continue;
        }
        const float weight = Load<float>(record + weight_field);
        if (first == 0) {
            first = record;
        } else if (weight > Load<float>(first + weight_field)) {
            second = first;
            first = record;
        } else if (second == 0 || weight > Load<float>(second + weight_field)) {
            second = record;
        }
    }
    return {first, second};
}

// The view's sky list (FUN_0141dca0) holds two meshes, one of which may be a sky model's mesh
// without a cube map: one of two blending skies then drops out. Two skies' weights add up to 1, so
// the last frame's missing sky stays with the rest of the weight until that is gone.
std::array<std::array<u8, SkyBytes>, 2> g_last_skies{};
u32 g_last_sky_count = 0;
std::array<u8, SkyBytes> g_kept_sky{};

// The two heaviest skies of the view's list with a cube map, and one the list left out.
std::pair<VAddr, VAddr> BlendingSkies(VAddr view) {
    const s32 count = Load<s32>(view + ViewSkyCount);
    auto [first, second] = HeaviestTwo(Load<VAddr>(view + ViewSkies), count, SkyBytes, SkyWeight,
                                       [](VAddr sky) { return Load<VAddr>(sky + SkyCube) != 0; });
    if (first != 0 && second == 0 && count >= 2) {
        const VAddr cube = Load<VAddr>(first + SkyCube);
        const float rest = 1.0f - Load<float>(first + SkyWeight);
        for (u32 i = 0; i < g_last_sky_count && rest > 0.0f; i++) {
            const VAddr last = reinterpret_cast<VAddr>(g_last_skies[i].data());
            if (Load<VAddr>(last + SkyCube) == cube) {
                continue;
            }
            g_kept_sky = g_last_skies[i];
            std::memcpy(g_kept_sky.data() + SkyWeight, &rest, sizeof(rest));
            second = reinterpret_cast<VAddr>(g_kept_sky.data());
            if (rest > Load<float>(first + SkyWeight)) {
                std::swap(first, second);
            }
            break;
        }
    }
    g_last_sky_count = 0;
    for (const VAddr sky : {first, second}) {
        if (sky != 0) {
            LoadBytes(g_last_skies[g_last_sky_count++].data(), sky, SkyBytes);
        }
    }
    return {first, second};
}

// The fog's state on the draw thread: the jitter clocks, and the inputs of the maps and their
// darkness with the counts of their changes.
struct FogState {
    float time = 0.0f;
    float shadow_time = 0.0f;
    std::array<std::array<float, 7>, 2> maps{};
    std::array<float, 3> sun{};
    std::array<u32, 2> map_changes{};
    std::array<u32, 2> darkness_changes{};
};
FogState g_fog;

// MotionBlur's velocity scale.
float BlurScale(VAddr view) {
    return 0.5f / std::max(MinFrameTime, Load<float>(view + ViewFrameTime)) *
           Load<float>(view + ViewBlur);
}

// The first point light the capture copies is logged once, to check its fields.
bool g_logged_point_light = false;

} // namespace

void WriteShadows(VAddr view, u8* packet, Writer& writer) {
    auto* shadows = reinterpret_cast<Scene::Shadows*>(packet + Scene::ShadowsOffset);
    LoadBytes(shadows->inverse_view, view + ViewInverse, MatrixBytes);
    u32 mask = 0;
    for (u32 c = 0; c < Scene::Cascades; c++) {
        const VAddr cascade = view + ViewCascades + c * CascadeBytes;
        mask |= (Load<u32>(cascade) != 0 ? 1u : 0u) << c;
        writer.SetDepthBias(c, Load<float>(cascade + CascadeBiasConstant),
                            Load<float>(cascade + CascadeBiasSlope));
        for (u32 table = 0; table < Scene::CasterTables; table++) {
            VAddr matrix = Load<VAddr>(view + ViewCasterTables + table * CasterTableBytes + c * 8);
            if (matrix == 0) {
                matrix = cascade + CascadeViewProjection;
            }
            LoadBytes(shadows->view_projection[c * Scene::CasterTables + table], matrix,
                      MatrixBytes);
            writer.SetCasterClip(c, table, reinterpret_cast<const float*>(matrix));
        }
    }
    writer.SetCascades(mask);
    // Clip depth grows away from the light, so the first cascade's depth row, negated, points
    // toward it. Row-vector matrices: a direction d maps to d * M.
    const auto vp = Load<std::array<float, 16>>(view + ViewCascades + CascadeViewProjection);
    const auto v = Load<std::array<float, 16>>(view + ViewMatrix);
    const std::array<float, 3> toward{-vp[2], -vp[6], -vp[10]};
    std::array<float, 4> direction{};
    for (u32 j = 0; j < 3; j++) {
        direction[j] = toward[0] * v[j] + toward[1] * v[4 + j] + toward[2] * v[8 + j];
    }
    const float length = std::sqrt(direction[0] * direction[0] + direction[1] * direction[1] +
                                   direction[2] * direction[2]);
    if (length > 0.0f) {
        for (u32 j = 0; j < 3; j++) {
            direction[j] /= length;
        }
    }
    std::memcpy(shadows->light_direction, direction.data(), sizeof(direction));
    LoadBytes(shadows->key_light_color, view + ViewKeyLight,
              sizeof(shadows->key_light_color) + sizeof(shadows->key_light_direction));
}

void WriteSky(VAddr frame_graph, VAddr view, u8* packet, Writer& writer) {
    const auto background = Load<std::array<float, 3>>(view + ViewBackground);
    const auto [first, second] = BlendingSkies(view);
    const u32 cube = first != 0 ? Textures::GetCube(Load<VAddr>(first + SkyCube)) : 0;
    writer.SetSky(cube, background);
    if (cube == 0) {
        return;
    }
    Scene::Sky sky{.cubes = {cube, 0}};
    const auto rotation = Load<Matrix>(view + ViewSkyRotation);
    auto camera = Load<Matrix>(view + ViewInverse);
    camera[12] = camera[13] = camera[14] = 0.0f;
    const Matrix inverse =
        Multiply(Load<Matrix>(view + ViewInverseProjection), Multiply(camera, rotation));
    std::memcpy(sky.inverse_view_projection, inverse.data(), sizeof(inverse));
    LoadBytes(sky.transforms[0], first, MatrixBytes);
    const float first_weight = Load<float>(first + SkyWeight);
    const u32 second_cube = second != 0 ? Textures::GetCube(Load<VAddr>(second + SkyCube)) : 0;
    float opacity = Load<float>(view + ViewCloudOpacity);
    if (second != 0) {
        // The clouds of two skies do not match: they thin out halfway through the blend.
        const float second_weight = Load<float>(second + SkyWeight);
        const float share = second_weight / (second_weight + first_weight);
        opacity *= std::abs(share - 0.5f) * 2.0f;
        if (second_cube != 0) {
            LoadBytes(sky.transforms[1], second, MatrixBytes);
            sky.cubes[1] = second_cube;
            sky.blend = share;
        }
    }
    const auto sun_color = Load<std::array<float, 3>>(view + ViewSunColor);
    std::memcpy(sky.sun_color, sun_color.data(), sizeof(sun_color));
    const auto travel = Load<std::array<float, 3>>(view + ViewSunTravel);
    for (u32 j = 0; j < 3; j++) {
        sky.sun_direction[j] =
            -(travel[0] * rotation[j] + travel[1] * rotation[4 + j] + travel[2] * rotation[8 + j]);
    }
    const float sun_size = Load<float>(view + ViewSunSize);
    sky.sun_size = sun_size == 0.0f ? -10.0f : sun_size * DegreesToRadians * 0.5f;
    sky.sun_outer = 1.0f / std::max(Load<float>(view + ViewSunOuter) * DegreesToRadians, 1e-6f);
    const VAddr cloud = Load<VAddr>(first + SkyCloud);
    if (cloud != 0) {
        // The game's default cloud texture is white, as handle 0 is.
        sky.cloud = Textures::Get(cloud);
        opacity = sky.cloud != 0 ? opacity : 0.0f;
    }
    sky.cloud_color[0] = sky.cloud_color[1] = sky.cloud_color[2] = 1.0f;
    sky.cloud_color[3] = opacity;
    const auto scroll = Load<std::array<float, 2>>(frame_graph + FrameGraphCloudScroll);
    const float cloud_scale = Load<float>(view + ViewCloudScale);
    const float cloud_size = Load<float>(view + ViewCloudSize);
    const float texcoord_scale = Load<float>(view + ViewCloudTexcoord) / cloud_size;
    const std::array<float, 4> layer0{cloud_scale, scroll[0], scroll[1], texcoord_scale};
    const std::array<float, 4> layer1{cloud_scale + Load<float>(view + ViewCloudScaleStep),
                                      cloud_size * 0.5f + scroll[0], scroll[1], texcoord_scale};
    std::memcpy(sky.cloud_layers[0], layer0.data(), sizeof(layer0));
    std::memcpy(sky.cloud_layers[1], layer1.data(), sizeof(layer1));
    sky.cloud_fade[0] = cloud_size * 0.5f;
    sky.cloud_fade[1] = 1.0f / cloud_size;
    std::memcpy(packet + Scene::SkyOffset, &sky, sizeof(sky));
}

void WriteParticleColorScene(VAddr view, u8* packet) {
    constexpr u64 ViewTargets = 0x10b0;
    constexpr float Quarter = 0.25f;
    const auto view_matrix = Load<std::array<float, 16>>(view + ViewMatrix);
    const auto projection = Load<std::array<float, 16>>(view + ViewProjection);
    std::array<float, Scene::ParticleColorSceneWords> words{};
    for (u32 row = 0; row < 4; row++) {
        for (u32 column = 0; column < 4; column++) {
            words[row * 4 + column] = view_matrix[column * 4 + row];
            words[16 + row * 4 + column] = projection[column * 4 + row];
        }
    }
    std::copy_n(words.begin(), 32, words.begin() + 32);
    const VAddr targets = Load<VAddr>(view + ViewTargets);
    const auto size = targets != 0 ? Load<std::array<float, 2>>(targets + TargetsSize)
                                   : std::array<float, 2>{1920.0f, 1080.0f};
    const std::array<float, 4> render = RenderSize(size[0], size[1]);
    words[64] = render[0] * Quarter;
    words[65] = render[1] * Quarter;
    words[66] = size[1] != 0.0f ? size[0] / size[1] : 0.0f;
    std::memcpy(packet + Scene::ParticleColorSceneOffset, words.data(), sizeof(words));
}

void WriteGrade(VAddr view, u8* packet) {
    Scene::Grade grade{};
    const auto exposure = Load<std::array<float, 4>>(view + ViewExposure);
    grade.exposure = exposure[0];
    grade.adaption_range = exposure[1];
    grade.adaption_speed =
        exposure[2] > 1.0f ? 1.0f : 1.0f - std::exp(-exposure[2] * AdaptionFrame);
    grade.key_value = exposure[3];
    const auto curves = Load<std::array<float, 4 * CurveKnots>>(view + ViewCurves);
    for (u32 channel = 0; channel < 3; channel++) {
        for (u32 knot = 0; knot < CurveKnots; knot++) {
            // Every curve is a difference from the straight line through the knots.
            const float value = curves[channel * CurveKnots + knot] +
                                curves[3 * CurveKnots + knot] - static_cast<float>(knot) / 6.0f;
            grade.knots[channel][knot] = std::clamp(value, 0.0f, 1.0f);
        }
    }
    const float lens = Load<float>(view + ViewLens);
    const float fluctuation = Load<float>(view + ViewFluctuation);
    if (lens <= 0.0f) {
        grade.distortion[0] = 1.0f;
        grade.distortion[1] = 1.0f;
        grade.distortion[2] = lens * LensInwardBend;
    } else {
        grade.distortion[0] = lens * LensOutwardScale;
        grade.distortion[1] = LensOutwardShape;
        grade.distortion[2] = 1.0f;
    }
    grade.fluctuation[0] = static_cast<float>(std::fmod(Load<double>(view + ViewTime) * 1.5, 6.28));
    grade.fluctuation[1] = std::max(0.0f, fluctuation * 2.0f);
    grade.saturation = Load<float>(view + ViewSaturation);
    grade.distorted = lens > 0.0f || fluctuation > 0.0f ? 1 : 0;
    const auto low = Load<std::array<float, 4>>(view + ViewBloomLow);
    const auto high = Load<std::array<float, 4>>(view + ViewBloomHigh);
    for (u32 i = 0; i < 4; i++) {
        grade.bloom_low[i] = low[i];
        grade.bloom_high[i] = high[i] == low[i] ? high[i] + BloomLevelStep : high[i];
    }
    grade.bloom_correction[0] = 1.0f / Load<float>(view + ViewBloomPower);
    LoadBytes(&grade.bloom_correction[1], view + ViewBloomCorrection, 3 * sizeof(float));
    LoadBytes(grade.bloom_depths, view + ViewBloomDepths, sizeof(grade.bloom_depths));
    const float strength = Load<float>(view + ViewBloomStrength);
    const auto color = Load<std::array<float, 3>>(view + ViewBloomColor);
    for (u32 i = 0; i < 3; i++) {
        grade.bloom_strength[i] = strength * color[i];
    }
    grade.bloom_strength[3] = strength != 0.0f ? 1.0f : 0.0f;
    grade.bloom_width[0] = Load<float>(view + ViewBloomWidth);
    grade.bloom_width[1] = Load<float>(view + ViewBloomWidth + 4);
    if (grade.bloom_width[1] == grade.bloom_width[0]) {
        grade.bloom_width[1] += BloomWidthStep;
    }
    grade.bloom_feedback = Load<float>(view + ViewBloomFeedback);
    std::memcpy(packet + Scene::GradeOffset, &grade, sizeof(grade));
}

FogHeader WriteFog(VAddr frame_graph, VAddr view, u8* packet) {
    Scene::Fog fog{};
    const auto number = [view](u64 field) { return Load<float>(view + field); };
    // The game's density from an opacity: -ln(1 - v) / 40, or 1 for an opacity of 1.
    const auto density = [](float v) { return v < 1.0f ? -0.025f * std::log(1.0f - v) : 1.0f; };
    const Matrix inverse_view = Load<Matrix>(view + ViewInverse);
    const Matrix to_fog = Multiply(inverse_view, Load<Matrix>(view + ViewFogSpace));
    const Matrix to_rotated = Multiply(inverse_view, Load<Matrix>(view + ViewSkyRotation));
    std::memcpy(fog.view_to_fog, to_fog.data(), sizeof(to_fog));
    std::memcpy(fog.view_to_world, inverse_view.data(), sizeof(inverse_view));
    std::memcpy(fog.view_to_rotated, to_rotated.data(), sizeof(to_rotated));
    const float depth_start = number(ViewGridNear);
    const float fog_distance = number(ViewFogDistance);
    fog.projection[0] = 1.0f / number(ViewProjectionX);
    fog.projection[1] = 1.0f / number(ViewProjectionY);
    fog.projection[2] = depth_start - fog_distance;
    fog.projection[3] = -depth_start;
    const auto cumulus_offsets = Load<std::array<float, 6>>(frame_graph + FrameGraphCumulusOffsets);
    for (u32 i = 0; i < 3; i++) {
        const float height = number(ViewCumulusHeight + i * 4);
        fog.cumulus[i][0] = number(ViewCumulusBase + i * 4) - 0.5f * height;
        fog.cumulus[i][1] = 2.0f / height;
        fog.cumulus[i][2] = density(number(ViewCumulusDensity + i * 4));
        fog.cumulus[i][3] = 1.0f / number(ViewCumulusScale + i * 4);
        fog.cumulus_offsets[i][0] = cumulus_offsets[i];
        fog.cumulus_offsets[i][1] = cumulus_offsets[3 + i];
    }
    const auto layer_offsets = Load<std::array<float, 4>>(frame_graph + FrameGraphLayerOffsets);
    const std::array<u64, 2> layer_fields{ViewStratus, ViewRegion};
    const std::array<u64, 2> layer_offset_fields{ViewStratusOffset, ViewRegionOffset};
    for (u32 i = 0; i < 2; i++) {
        const u64 field = layer_fields[i];
        const float height = number(field + 4);
        fog.layers[i][0] = number(field);
        fog.layers[i][1] = 2.0f / height;
        fog.layers[i][2] = density(number(field + 8));
        fog.layers[i][3] = 0.25f / height;
        fog.layer_offsets[i][0] = number(layer_offset_fields[i]) + layer_offsets[i * 2];
        fog.layer_offsets[i][1] = number(layer_offset_fields[i] + 4) + layer_offsets[i * 2 + 1];
        fog.layer_offsets[i][2] = number(field + 8) * number(field + 12);
    }
    const float light = 0.01f * number(ViewFogLight);
    const float least_density = number(ViewFogExtinctionDensity);
    for (u32 i = 0; i < 3; i++) {
        fog.light_color[i] = number(ViewFogLightColor + i * 4) * light;
    }
    fog.light_color[3] =
        0.1f * number(ViewFogExtinction) +
        (least_density < 1.0f ? std::log(1.0f - least_density) / (depth_start - fog_distance)
                              : 1.0f);
    for (u32 i = 0; i < 3; i++) {
        fog.light_direction[i] = number(ViewSunView + i * 4);
    }
    LoadBytes(fog.noise, frame_graph + FrameGraphFogScroll, 3 * sizeof(float));
    fog.noise[3] = 0.2f * number(ViewFogNoise);
    const auto phase = [](float g, float* out) {
        out[0] = (1.0f - g * g) * 0.07957747f;
        out[1] = g * g + 1.0f;
        out[2] = g + g;
    };
    phase(number(ViewFogPhaseAir), fog.phase_air);
    phase(number(ViewFogPhaseCloud), fog.phase_cloud);
    const float cloud = std::exp(number(ViewFogCloud));
    for (u32 i = 0; i < 3; i++) {
        fog.cloud_color[i] = number(ViewFogColor + i * 4) * cloud;
    }
    fog.cloud_color[3] = 1.0f;
    fog.depth_scale = (fog_distance - depth_start) * 0.025f;
    fog.darkness_scale = number(ViewFogDarkness) * 16.0f;
    fog.noise_scale = number(ViewFogNoise + 4);
    fog.noise_attenuation = number(ViewFogNoise + 8);
    const float shadow = number(ViewFogShadow);
    const float cloud_shadow = number(ViewFogCloudShadow);
    fog.shadow_darkness = shadow > 0.0f ? 1.0f : 0.0f;
    fog.cloud_shadow = cloud_shadow;
    // The game moves its clocks inside the frame graph, after the capture.
    const float step = number(ViewTimeStep);
    const auto advance = [step](float& clock) {
        clock += step;
        clock = clock > FogClockWrap ? 0.0f : clock;
        return clock;
    };
    fog.time = advance(g_fog.time);
    const bool shadowed = shadow > 0.0f || cloud_shadow != 0.0f;
    fog.shadow_time = shadowed ? advance(g_fog.shadow_time) : g_fog.shadow_time;
    const float depth_range = number(ViewDepthRange);
    const float scale = 1.0f / (depth_start * (depth_range + depth_range));
    fog.apply_depth[0] = (depth_start - depth_range) * scale;
    fog.apply_depth[1] = (depth_range + depth_start) * scale;
    fog.apply_depth[2] = depth_start;
    fog.apply_depth[3] = 1.0f / (fog_distance - depth_start);
    LoadBytes(fog.apply_color, view + ViewFogColor, sizeof(fog.apply_color));
    LoadBytes(fog.eye, view + ViewRotatedEye, 3 * sizeof(float));
    fog.eye[3] = 1.0f;
    fog.puddle_height = number(ViewPuddle);
    fog.puddle_density = 0.1f * number(ViewPuddle + 4);
    fog.puddle_range = fog_distance - depth_start;
    const VAddr textures = Load<VAddr>(frame_graph + FrameGraphFogTextures);
    const auto cumulus = [textures](u32 i) {
        return Textures::Get(textures != 0 && i < FogCumulusCount
                                 ? Load<VAddr>(textures + FogCumulusTextures + i * 8)
                                 : 0);
    };
    fog.cumulus_texture = cumulus(0);
    const std::array<u64, 2> bake_fields{ViewStratusBake, ViewRegionBake};
    const auto sun = Load<std::array<float, 3>>(view + ViewSunTravel);
    const bool sun_moved = sun != g_fog.sun;
    g_fog.sun = sun;
    for (u32 i = 0; i < 2; i++) {
        auto inputs = Load<std::array<float, 7>>(view + bake_fields[i]);
        for (u32 k = 0; k < 6; k++) {
            fog.bakes[i][k] = inputs[k];
        }
        fog.bake_cumulus[i] = cumulus(static_cast<u32>(static_cast<s32>(inputs[6])));
        // The handle stands in for the index, so a texture that arrives late bakes again.
        inputs[6] = static_cast<float>(fog.bake_cumulus[i]);
        if (inputs != g_fog.maps[i]) {
            g_fog.maps[i] = inputs;
            g_fog.map_changes[i]++;
            g_fog.darkness_changes[i]++;
        } else if (sun_moved) {
            g_fog.darkness_changes[i]++;
        }
    }
    std::memcpy(fog.sun, sun.data(), sizeof(sun));
    std::memcpy(packet + Scene::FogOffset, &fog, sizeof(fog));
    FogHeader header{
        .flags = shadowed ? Scene::FogShadow : 0,
        .maps = g_fog.map_changes,
        .darkness = g_fog.darkness_changes,
    };
    for (u32 i = 0; i < 2; i++) {
        const VAddr memory = Load<VAddr>(frame_graph + FrameGraphFogNoise[i] + TextureRecordMemory);
        header.noise[i] = memory != 0 ? Load<VAddr>(memory) : 0;
    }
    return header;
}

void WriteMotionBlur(VAddr frame_graph, VAddr view, u8* packet) {
    const VAddr targets = Load<VAddr>(frame_graph + FrameGraphTargets);
    if (targets == 0) {
        return;
    }
    const float scale = BlurScale(view);
    const auto game_size = Load<std::array<float, 4>>(targets + TargetsSize);
    const std::array<float, 4> size = RenderSize(game_size[0], game_size[1]);
    const vk::Extent2D compressed = DynamicResolution::FrameExtent(
        Upscaler::RenderExtent({Load<u16>(targets + TargetsCompressedWidth),
                                Load<u16>(targets + TargetsCompressedHeight)}),
        FrameScale());
    Scene::MotionBlur blur{
        .velocity_scale = scale,
        .tile_velocity_scale = scale,
        .tile_width = compressed.width / MotionBlurTileColumns,
        .tile_height = compressed.height / MotionBlurTileRows,
        .blur_velocity_scale = scale,
    };
    std::memcpy(blur.target_size, size.data(), sizeof(blur.target_size));
    std::memcpy(blur.tile_target_size, size.data(), sizeof(blur.tile_target_size));
    std::memcpy(blur.blur_target_size, size.data(), sizeof(blur.blur_target_size));
    LoadBytes(blur.inverse_z, view + ViewInverseConstants + 8, sizeof(blur.inverse_z));
    LoadBytes(blur.inverse_view, view + ViewInverseConstants, sizeof(blur.inverse_view));
    std::memcpy(packet + Scene::MotionBlurOffset, &blur, sizeof(blur));
}

void WriteCamera(VAddr view, u8* packet) {
    Scene::Camera camera{
        .time = Load<double>(view + ViewTime),
        .time_step = Load<float>(view + ViewFrameTime),
        .blur_scale = BlurScale(view),
    };
    const Matrix world_to_clip =
        Multiply(Load<Matrix>(view + ViewMatrix), Load<Matrix>(view + ViewProjection));
    std::memcpy(camera.world_to_clip, world_to_clip.data(), sizeof(world_to_clip));
    LoadBytes(camera.inverse_view, view + ViewInverse, sizeof(camera.inverse_view));
    std::memcpy(packet + Scene::CameraOffset, &camera, sizeof(camera));
}

u32 WriteLight(VAddr frame_graph, VAddr view, u8* packet) {
    Scene::Light light{};
    const auto number = [view](u64 field) { return Load<float>(view + field); };
    const auto copy = [view](float* out, u64 field, size_t bytes) {
        LoadBytes(out, view + field, bytes);
    };
    const auto inverse_view = Load<Matrix>(view + ViewInverse);
    for (u32 c = 0; c < Scene::Cascades; c++) {
        const Matrix projection = Multiply(
            inverse_view, Load<Matrix>(view + ViewCascades + c * CascadeBytes + CascadeTexture));
        const Matrix inverse = Invert(projection);
        std::memcpy(light.shadow_projection[c], projection.data(), sizeof(projection));
        std::memcpy(light.inverse_shadow_projection[c], inverse.data(), sizeof(inverse));
    }
    const Matrix view_to_sky = Multiply(inverse_view, Load<Matrix>(view + ViewSkyRotation));
    std::memcpy(light.view_to_sky, view_to_sky.data(), sizeof(view_to_sky));
    const Matrix view_to_previous =
        Multiply(inverse_view, Load<Matrix>(view + ViewPreviousViewProjection));
    std::memcpy(light.view_to_previous, view_to_previous.data(), sizeof(view_to_previous));
    light.depth_range = number(ViewDepthRange);
    copy(light.inverse_projection, ViewProjectionTerms, sizeof(light.inverse_projection));
    copy(light.split_depths, ViewSplitDepths, sizeof(light.split_depths));
    copy(light.light_color, ViewKeyLight, sizeof(light.light_color));
    copy(light.light_direction, ViewKeyLight + 0x10, sizeof(light.light_direction));
    const auto occluder_direction = Load<std::array<float, 3>>(view + ViewOccluderDirection);
    for (u32 j = 0; j < 3; j++) {
        light.occluder_direction[j] = -occluder_direction[j];
    }
    copy(light.gradation_high, ViewGradation, 3 * sizeof(float));
    copy(light.gradation_middle, ViewGradation + 12, 3 * sizeof(float));
    copy(light.gradation_low, ViewGradation + 24, 3 * sizeof(float));
    copy(light.contour_color, ViewContourColor, sizeof(light.contour_color));
    copy(light.specular_fade, ViewSpecularFade, sizeof(light.specular_fade));
    const auto inverse_length = [&number](u64 start, u64 end) {
        return 1.0f / std::max(number(end) - number(start), MinFadeDistance);
    };
    light.shadow_fade_start = number(ViewShadowEnd) - ShadowEndFade;
    light.ibl_intensity = number(ViewAmbient);
    light.contour_blend = number(ViewContourBlend);
    light.contour_distant_blend = number(ViewContourDistantBlend);
    light.contour_start = number(ViewContourStart);
    light.contour_range = inverse_length(ViewContourStart, ViewContourEnd);
    light.gradation_start = number(ViewGradationStart);
    light.gradation_range = inverse_length(ViewGradationStart, ViewGradationEnd);
    light.background_start = number(ViewBackgroundStart);
    light.background_range = inverse_length(ViewBackgroundStart, ViewBackgroundEnd);
    light.background_intensity = number(ViewBackgroundIntensity);
    light.background_lod = number(ViewBackgroundLod);
    light.hatching_intensity = 2.0f * number(ViewHatching);
    light.occlusion_intensity = OcclusionScale * number(ViewOcclusion);
    light.occlusion_select = number(ViewOcclusionSelect);
    light.toning = number(ViewToning) + 1.0f;
    const auto& occluder =
        Load<s32>(view + ViewOccluderMode) > 0 ? OccluderModeConstants : OccluderConstants;
    light.occluder_intensity = occluder[0];
    light.occluder_penumbra = occluder[1];
    light.occluder_range = occluder[2];
    const VAddr spheres = Load<VAddr>(view + ViewOccluders);
    light.occluders = spheres != 0 ? std::clamp<s32>(Load<s32>(view + ViewOccluderCount), 0,
                                                     static_cast<s32>(Scene::MaxOccluders))
                                   : 0;
    LoadBytes(light.occluder_spheres, spheres, light.occluders * sizeof(light.occluder_spheres[0]));
    for (u32 i = 0; i < light.occluders; i++) {
        // How far from the eye deferred.frag's OccluderTerm can shade for this sphere, with a
        // margin for the rounding of the pixels' places.
        const float* sphere = light.occluder_spheres[i];
        const float along = 1.0f / light.occluder_range;
        const float reach = std::sqrt(along * along + 0.8f * along / light.occluder_penumbra +
                                      sphere[3] * sphere[3]);
        light.occluder_end = std::max(light.occluder_end, (reach - sphere[2]) * 1.001f + 0.01f);
    }
    const auto [first, second] =
        HeaviestTwo(Load<VAddr>(view + ViewAmbientLights), Load<s32>(view + ViewAmbientLightCount),
                    AmbientLightBytes, AmbientLightWeight, [](VAddr) { return true; });
    const auto cube = [](VAddr record, u64 field) {
        return Textures::GetCube(record != 0 ? Load<VAddr>(record + field) : 0);
    };
    light.radiance[0] = cube(first, AmbientLightRadiance);
    light.irradiance[0] = cube(first, AmbientLightIrradiance);
    light.radiance[1] = cube(second, AmbientLightRadiance);
    light.irradiance[1] = cube(second, AmbientLightIrradiance);
    if (second != 0) {
        const float second_weight = Load<float>(second + AmbientLightWeight);
        light.ibl_blend = second_weight / (second_weight + Load<float>(first + AmbientLightWeight));
    }
    LoadBytes(light.sh, frame_graph + FrameGraphSh, sizeof(light.sh));
    light.grid_scale[0] = number(ViewProjectionX);
    light.grid_scale[1] = number(ViewProjectionY);
    light.grid_start = number(ViewGridNear);
    light.shadow_influence = number(ViewShadowInfluence);
    const VAddr point_lights = Load<VAddr>(view + ViewPointLights);
    if (point_lights != 0) {
        light.point_lights = PointLightCount(view);
        LoadBytes(packet + Scene::PointLightsOffset, point_lights,
                  light.point_lights * sizeof(Scene::PointLight));
        if (light.point_lights != 0 && !g_logged_point_light) {
            g_logged_point_light = true;
            const auto first = Load<Scene::PointLight>(point_lights);
            LOG_INFO(Render_Vulkan,
                     "GR2port point lights: {} in the view, the first at ({:.2f} {:.2f} {:.2f}) "
                     "with range {:.2f}, colour ({:.2f} {:.2f} {:.2f}), falloff from {:.2f} by "
                     "power {:.2f}, shadow {:.2f}; shadow influence {:.2f}",
                     light.point_lights, first.position[0], first.position[1], first.position[2],
                     first.range, first.color[0], first.color[1], first.color[2],
                     first.falloff_start, first.falloff_power, first.shadow,
                     light.shadow_influence);
        }
    }
    const VAddr targets = Load<VAddr>(frame_graph + FrameGraphTargets);
    light.shadow_trace = Load<s32>(view + ViewShadowTrace) > 0 && targets != 0 ? 1 : 0;
    if (light.shadow_trace != 0) {
        Scene::ShadowTrace trace{
            .lights = light.point_lights,
            .radius = ShadowTraceRadius,
            .density = ShadowTraceDensity,
            .jitter = ShadowTraceJitter,
        };
        copy(trace.projection, ViewProjection, sizeof(trace.projection));
        copy(trace.inverse_view, ViewInverseConstants, sizeof(trace.inverse_view));
        const auto game_size = Load<std::array<float, 2>>(targets + TargetsSize);
        const std::array<float, 4> size = RenderSize(game_size[0], game_size[1]);
        std::memcpy(trace.target_size, size.data(), sizeof(trace.target_size));
        std::memcpy(packet + Scene::ShadowTraceOffset, &trace, sizeof(trace));
    }
    std::memcpy(packet + Scene::LightOffset, &light, sizeof(light));
    return light.point_lights;
}

} // namespace Gr2Port::Capture
