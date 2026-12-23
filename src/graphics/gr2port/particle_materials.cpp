// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "graphics/gr2port/capture_math.h"
#include "graphics/gr2port/particle_materials.h"
#include "graphics/gr2port/textures.h"

namespace Gr2Port::ParticleMaterials {

namespace {

using Capture::Linear;
using Capture::LoadBytes;

// The colours a mesh particle's height blends between, on its object or else its shape.
constexpr u64 ObjectGradationHigh = 0x2e0;
constexpr u64 ObjectGradationLow = 0x2f0;
constexpr u64 ShapeGradationHigh = 0x40;
constexpr u64 ShapeGradationLow = 0x50;
constexpr float GradationNone = 0.5f;
constexpr float GradationLeast = 1e-6f;
// A G2_BG_Main material, as FUN_01401c50 reads it for mesh particles.
constexpr u64 SurfacePunchThrough = 0x14;
constexpr u64 SurfaceFlags = 0x28;
constexpr u32 SurfaceFlagPunchThrough = 2;
constexpr u64 SurfaceValues = 0x2c;
constexpr u64 SurfaceEmissive = 0x38;
constexpr u64 SurfaceLayeredValues = 0x3c;
constexpr u64 SurfaceLayeredEmissive = 0x4c;
constexpr u64 SurfaceHatching = 0x50;
constexpr u64 SurfaceColorScale = 0x54;
constexpr u64 SurfaceLayeredColorScale = 0x60;
constexpr u64 SurfaceColorMap = 0x20;
constexpr u64 SurfaceNormalMap = 0x70;
constexpr u64 SurfaceMask = 0x78;
constexpr u64 SurfaceLayeredColorMap = 0x80;
constexpr u64 SurfaceLayeredNormalMap = 0x88;
constexpr float SurfacePunchThroughLeast = 0.005f;
constexpr float SurfacePunchThroughMost = 0.995f;
constexpr float SurfaceEmissiveScale = 1.0f / 6.0f;
constexpr float SurfaceLastConstant = 3.0f;
// A map of such a material: its own texture or else a shared one, each with its object at +8, and
// its transform, and the kind of a texture's object.
constexpr u64 MapOwnTexture = 0x20;
constexpr u64 MapSharedTexture = 0x18;
constexpr u64 MapOffset = 0x70;
constexpr u64 MapRepeat = 0x68;
constexpr u64 TextureKind = 0x64;
// A G2_BG_Gem material, as FUN_013fc280 reads it for kind 4's gem meshes. GemValues holds the
// normal scale, roughness, metallic and translucency.
constexpr u64 GemColorMap = 0x20;
constexpr u64 GemColorScale = 0x2c;
constexpr u64 GemValues = 0x38;
constexpr u64 GemEmissive = 0x48;
constexpr u64 GemRefraction = 0x4c;
constexpr u64 GemColor = 0x50;
constexpr u64 GemRadius = 0x5c;
constexpr u64 GemNormalMap = 0x60;
constexpr float GemEmissiveScale = 1.0f / 6.0f;
constexpr float GemRefractionScale = 1.000292f;
constexpr float GemLeastRadius = 1e-6f;
constexpr float GemAspect = 16.0f / 9.0f;
// A G2_EF_Main material, as FUN_014147a0 reads it for kind 4's effect meshes. EffectVectors holds
// the blend method, colour scale, alpha scale and contrast; EffectLineValues the z scale, the
// lines' places and widths and the distortion's scale.
constexpr u64 EffectAlphaRef = 0x14;
constexpr std::array<u64, 4> EffectColorMaps{0x20, 0x30, 0x38, 0x40};
constexpr u64 EffectDisplacementMap = 0x28;
constexpr u64 EffectVectors = 0x48;
constexpr u64 EffectLineColor0 = 0x88;
constexpr u64 EffectSoftness = 0x94;
constexpr u64 EffectLineColor1 = 0x98;
constexpr u64 EffectLineValues = 0xa4;
constexpr u64 EffectDisplacementIntensity = 0xbc;
constexpr u64 EffectZOffset = 0xc0;
constexpr u64 EffectToning = 0xc4;
constexpr u64 EffectBaseColor = 0xcc;
constexpr u64 EffectColorScale = 0xd8;
constexpr u64 EffectAlphaScale = 0xdc;
constexpr u64 EffectFresnelLow = 0xe0;
constexpr u64 EffectFresnelHigh = 0xe4;
constexpr u64 EffectDirectionalRange = 0xe8;
constexpr u64 EffectFlags = 0xf4;
// The flags gain a bit for each colour map whose texture's object has kind EffectMapKind.
constexpr s32 EffectMapKind = 4;
constexpr std::array<u32, 4> EffectMapKindFlags{0x10000000, 0x20000000, 0x40000000, 0x80000000};
constexpr float EffectFresnelGap = 0.0001f;
// The object's alpha, which scales the effect's.
constexpr u64 ObjectAlpha = 0x234;

// A map's texture, or 0.
VAddr MapTexture(VAddr map) {
    if (map == 0) {
        return 0;
    }
    const VAddr texture = Load<VAddr>(map + MapOwnTexture);
    return texture != 0 ? texture : Load<VAddr>(map + MapSharedTexture);
}

// A map's handle; 0 for white or for a texture the renderer does not hold.
u32 MapHandle(VAddr map) {
    const VAddr texture = MapTexture(map);
    return texture != 0 ? Textures::Get(texture + ObjectOfReference) : 0;
}

// A map's transform, as the programs read it: offset, then repeat.
void ReadMapTransform(VAddr map, float* out) {
    if (map == 0) {
        return;
    }
    LoadBytes(out, map + MapOffset, 2 * sizeof(float));
    LoadBytes(out + 2, map + MapRepeat, 2 * sizeof(float));
}

// The gradation at low and high when high does not lie under low; returns whether it does not.
bool ReadGradation(VAddr low_at, VAddr high_at, float* out) {
    const auto low = Load<std::array<float, 4>>(low_at);
    auto high = Load<std::array<float, 4>>(high_at);
    if (high[3] < low[3]) {
        return false;
    }
    const float span = high[3] - low[3];
    high[3] = span <= GradationLeast ? 0.0f : 1.0f / span;
    std::memcpy(out, low.data(), sizeof(low));
    std::memcpy(out + 4, high.data(), sizeof(high));
    return true;
}

} // namespace

void WriteSurfaceMaterial(Scene::ParticleDraw& record, VAddr material, VAddr object, VAddr shape,
                          VAddr system) {
    std::array<float, 56> vertex{};
    for (u32 matrix = 0; matrix < 3; matrix++) {
        for (u32 d = 0; d < 4; d++) {
            vertex[matrix * 16 + d * 5] = 1.0f;
        }
    }
    if (!ReadGradation(object + ObjectGradationLow, object + ObjectGradationHigh, &vertex[48]) &&
        !ReadGradation(shape + ShapeGradationLow, shape + ShapeGradationHigh, &vertex[48])) {
        for (u32 i = 0; i < 3; i++) {
            vertex[48 + i] = GradationNone;
            vertex[52 + i] = GradationNone;
        }
    }
    std::memcpy(record.vertex_constants, vertex.data(), sizeof(vertex));

    const VAddr color_map = Load<VAddr>(material + SurfaceColorMap);
    const VAddr normal_map = Load<VAddr>(material + SurfaceNormalMap);
    const VAddr mask = Load<VAddr>(material + SurfaceMask);
    const VAddr layered_color = Load<VAddr>(material + SurfaceLayeredColorMap);
    const VAddr layered_normal = Load<VAddr>(material + SurfaceLayeredNormalMap);
    std::array<float, 40> pixel{};
    LoadBytes(&pixel[0], material + SurfaceColorScale, 3 * sizeof(float));
    pixel[3] = (Load<u32>(material + SurfaceFlags) & SurfaceFlagPunchThrough) != 0
                   ? std::clamp(Load<float>(material + SurfacePunchThrough),
                                SurfacePunchThroughLeast, SurfacePunchThroughMost)
                   : -1.0f;
    LoadBytes(&pixel[4], material + SurfaceLayeredColorScale, 3 * sizeof(float));
    pixel[7] = 1.0f;
    ReadMapTransform(color_map, &pixel[8]);
    ReadMapTransform(layered_color, &pixel[12]);
    ReadMapTransform(normal_map, &pixel[16]);
    ReadMapTransform(layered_normal, &pixel[20]);
    ReadMapTransform(mask, &pixel[24]);
    // The system's attribute fades the particle out by the screen door.
    const float remaining = 1.0f - Load<float>(system + SystemAttribute);
    pixel[28] = 1.0f - remaining * remaining * remaining * remaining;
    LoadBytes(&pixel[29], material + SurfaceValues, 3 * sizeof(float));
    pixel[32] = Load<float>(material + SurfaceEmissive) * SurfaceEmissiveScale;
    LoadBytes(&pixel[33], material + SurfaceLayeredValues, 4 * sizeof(float));
    pixel[37] = Load<float>(material + SurfaceLayeredEmissive) * SurfaceEmissiveScale;
    pixel[38] = Load<float>(material + SurfaceHatching);
    pixel[39] = SurfaceLastConstant;
    std::memcpy(record.pixel_constants, pixel.data(), sizeof(pixel));

    record.maps[0] = MapHandle(color_map);
    record.maps[1] = MapHandle(normal_map);
    record.maps[2] = MapHandle(mask);
    record.maps[3] = MapHandle(layered_color);
    record.maps[4] = MapHandle(layered_normal);
}

void WriteGemMaterial(Scene::ParticleDraw& record, VAddr material) {
    std::array<float, 72> pixel{};
    LoadBytes(&pixel[0], material + GemColorScale, 3 * sizeof(float));
    pixel[3] = 1.0f;
    LoadBytes(&pixel[4], material + GemColor, 3 * sizeof(float));
    pixel[7] = 1.0f;
    pixel[8] = 1.0f;
    pixel[9] = 1.0f;
    const float radius = std::abs(Load<float>(material + GemRadius));
    pixel[12] = 1.0f / std::max(GemLeastRadius, radius);
    pixel[13] = 1.0f / std::max(GemLeastRadius, radius * GemAspect);
    LoadBytes(&pixel[14], material + GemValues, 4 * sizeof(float));
    pixel[18] = Load<float>(material + GemEmissive) * GemEmissiveScale;
    pixel[19] = GemRefractionScale / Load<float>(material + GemRefraction);
    std::memcpy(record.pixel_constants, pixel.data(), sizeof(pixel));
    record.maps[0] = MapHandle(Load<VAddr>(material + GemColorMap));
    record.maps[1] = MapHandle(Load<VAddr>(material + GemNormalMap));
}

void WriteEffectMaterial(Scene::ParticleDraw& record, VAddr material, VAddr object, VAddr context,
                         u32 point_lights) {
    std::array<float, 104> vertex{};
    const VAddr displacement = Load<VAddr>(material + EffectDisplacementMap);
    ReadMapTransform(displacement, &vertex[96]);
    vertex[100] = Load<float>(material + EffectZOffset);
    vertex[101] = Load<float>(material + EffectDisplacementIntensity);
    u32 flags = Load<u32>(material + EffectFlags);
    std::memcpy(&vertex[102], &flags, sizeof(flags));
    std::memcpy(record.vertex_constants, vertex.data(), sizeof(vertex));

    std::array<float, 72> pixel{};
    LoadBytes(&pixel[0], context + ContextScreen, 4 * sizeof(float));
    LoadBytes(&pixel[4], material + EffectVectors, 16 * sizeof(float));
    for (u32 i = 0; i < EffectColorMaps.size(); i++) {
        const VAddr map = Load<VAddr>(material + EffectColorMaps[i]);
        ReadMapTransform(map, &pixel[20 + i * 4]);
        const VAddr texture = MapTexture(map);
        if (texture != 0 && Load<s32>(texture + ObjectOfReference + TextureKind) == EffectMapKind) {
            flags |= EffectMapKindFlags[i];
        }
        record.maps[i] = MapHandle(map);
    }
    pixel[36] = Load<float>(material + EffectColorScale);
    pixel[37] = Load<float>(material + EffectAlphaRef);
    const float fresnel_low = Load<float>(material + EffectFresnelLow);
    const float fresnel_high = Load<float>(material + EffectFresnelHigh);
    pixel[38] = fresnel_low;
    pixel[39] = fresnel_high == fresnel_low ? fresnel_high + EffectFresnelGap : fresnel_high;
    for (u32 i = 0; i < 3; i++) {
        pixel[40 + i] = Linear(Load<float>(material + EffectLineColor0 + i * 4));
        pixel[44 + i] = Linear(Load<float>(material + EffectLineColor1 + i * 4));
        pixel[64 + i] = Linear(Load<float>(material + EffectBaseColor + i * 4));
    }
    pixel[43] = Load<float>(material + EffectSoftness);
    LoadBytes(&pixel[47], material + EffectLineValues, 6 * sizeof(float));
    LoadBytes(&pixel[53], context + ContextLight, 3 * sizeof(float));
    LoadBytes(&pixel[56], context + ContextLightDirection, 3 * sizeof(float));
    pixel[59] = Load<float>(object + ObjectAlpha) * Load<float>(material + EffectAlphaScale);
    const float clip_x = Load<float>(context + ContextClip);
    const float clip_y = Load<float>(context + ContextClip + 4);
    const float scale = 1.0f / (clip_x * (clip_y + clip_y));
    pixel[60] = (clip_x - clip_y) * scale;
    pixel[61] = (clip_y + clip_x) * scale;
    pixel[62] = Load<float>(material + EffectToning);
    std::memcpy(&pixel[67], &flags, sizeof(flags));
    std::memcpy(&pixel[68], &point_lights, sizeof(point_lights));
    pixel[69] = Load<float>(material + EffectDirectionalRange);
    std::memcpy(record.pixel_constants, pixel.data(), sizeof(pixel));
    record.mesh.displacement = MapHandle(displacement);
}

} // namespace Gr2Port::ParticleMaterials
