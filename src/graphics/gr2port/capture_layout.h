// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>

#include "common/types.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/scene.h"

// Where the game keeps what the capture reads: offsets into its view, items, deformer records and
// constants, and the tables of its item categories.
namespace Gr2Port::Capture {

// View: item pool base, sort key count, key array end, per-category counts and first keys, and
// the list of BG_Main items drawn instanced.
constexpr u64 ViewItems = 0xb60;
constexpr u64 ViewKeyCount = 0xb58;
constexpr u64 ViewKeys = 0xb70;
constexpr u64 ViewCategoryCount = 0xecc;
constexpr u64 ViewCategoryFirst = 0xe34;
constexpr u64 ViewBatchList = 0xb80;
// View: the bytes of its pool, which holds the items, 64 bytes each, and at its end their 4-byte
// sort keys (GamePatches' FramePools).
constexpr u64 ViewItemPoolBytes = 0xb5c;
constexpr u32 PooledItemBytes = 64 + 4;
// The game's limit on the list of BG_Main items drawn instanced (FUN_0084b700), twice its own
// (GamePatches' LimitSites).
constexpr s32 BatchListBound = 0x20000;
// View: pointers to the deformer records, in 0x40-byte slots, and to the list of their slot
// indices, and that list's range of each deformer kind, as u16s.
constexpr u64 ViewDeformers = 0xbb8;
constexpr u64 ViewDeformerList = 0xbd0;
constexpr u64 ViewDeformerRanges = 0xfb0;
constexpr u32 KindSkin = 0;
// Skin record: the vertex buffer objects of the instance, the skin and the shape, then the palette,
// bone count, shape and constants {vertices, stride, normal offset, tangent offset}.
constexpr u64 SkinOutput = 0x10;
constexpr u64 SkinStream = 0x18;
constexpr u64 SkinSource = 0x20;
constexpr u64 SkinPalette = 0x28;
constexpr u64 SkinBones = 0x30;
constexpr u64 SkinShape = 0x38;
constexpr u64 SkinConstants = 0x40;
// The game's Skin program reads and writes positions as RGB32 FLOAT at offset 0.
constexpr u32 SkinPosition = 3u << 8;
constexpr u32 SkinGroupSize = 64;
constexpr u32 KindSoftBody = 1;
// SoftBody record. Its palette is set when Skin deforms the instance first: the anchors then come
// from the instance. Particles, constraints and map (vertex to particle) are buffer objects of the
// shape's SoftBody object. The constants are of the reset or else the simulate program, then write.
constexpr u64 SoftBodyOutput = 0x10;
constexpr u64 SoftBodySource = 0x20;
constexpr u64 SoftBodyPalette = 0x28;
constexpr u64 SoftBodyShape = 0x38;
constexpr u64 SoftBodyParticles = 0x40;
constexpr u64 SoftBodyConstraints = 0x48;
constexpr u64 SoftBodyMap = 0x50;
constexpr u64 SoftBodyReset = 0x60;
constexpr u64 SoftBodySimulate = 0x68;
constexpr u64 SoftBodyWrite = 0x70;
// Constant words. The depth fade is two words, SimulateFade and the next.
constexpr u32 SimulateWords = 60;
constexpr u32 ResetWords = 20;
constexpr u32 WriteWords = 20;
constexpr u32 SimulateGrid = 0x10;
constexpr u32 SimulateStride = 0x2d;
constexpr u32 SimulateParticles = 0x2e;
constexpr u32 SimulateIterations = 0x2f;
constexpr u32 SimulateSpheres = 0x31;
constexpr u32 SimulateFade = 0x32;
constexpr u32 SimulateDrag = 0x34;
constexpr u32 SimulateStep = 0x3b;
constexpr u32 ResetStride = 0x11;
constexpr u32 ResetParticles = 0x12;
constexpr u32 WriteVertices = 0x10;
constexpr u32 WriteStride = 0x11;
// The game's drag and step in seconds, which the frame rate patches replace. The renderer moves the
// cloth in the game's own steps of a 30 fps frame.
constexpr float SoftBodyDrag = 0.998f;
constexpr float SoftBodyStep = 1.0f / 30.0f;
// The game's programs read the normal at offset 12.
constexpr u32 MinSoftBodyStride = 16;
constexpr u32 MaxIterations = 16;
constexpr u32 SoftBodyGroupSize = 64;
// View: the effector grid, whose depth runs from ViewGridNear to GridFar, with its clip matrix, the
// projection's x and y scales, and the effector spheres.
constexpr u64 ViewGridNear = 0x120;
constexpr u64 ViewGridMatrix = 0x130;
constexpr u64 ViewProjectionX = 0xa0;
constexpr u64 ViewProjectionY = 0xb4;
constexpr u64 ViewSpheres = 0xc30;
constexpr u64 ViewSphereCount = 0xc38;
constexpr u64 SphereBytes = 32;
constexpr float GridFar = 40.0f;
constexpr float GridFadeStart = 32.0f;
// View: the point lights, 48 bytes each, their count, and how much they fade where the key light is
// shadowed.
constexpr u64 ViewPointLights = 0xc10;
constexpr u64 ViewPointLightCount = 0xc18;
// ShadowTrace runs when this count is above 0. The frame graph's targets hold the game's target
// size.
constexpr u64 ViewShadowTrace = 0xc1c;
constexpr u64 ViewInverseConstants = 0x820;
constexpr u64 FrameGraphTargets = 0x1f98;
constexpr u64 TargetsSize = 0x92d0;
constexpr float ShadowTraceRadius = 0.4f;
constexpr float ShadowTraceDensity = 1.6f;
constexpr float ShadowTraceJitter = 0.9f;
// MotionBlur's velocity scale: the view's blur +0x208 over twice the frame's time +0x1080, which
// counts as at least a 60th of a second. The targets' compressed image +0x8bd8 holds its size at
// +0x14 and +0x16, and tiles span a 64th of its width and a 60th of its height.
constexpr u64 ViewBlur = 0x208;
constexpr u64 ViewFrameTime = 0x1080;
constexpr float MinFrameTime = 1.0f / 60.0f;
constexpr u64 TargetsCompressedWidth = 0x8bec;
constexpr u64 TargetsCompressedHeight = 0x8bee;
constexpr u32 MotionBlurTileColumns = 64;
constexpr u32 MotionBlurTileRows = 60;
constexpr u64 ViewShadowInfluence = 0x890;
// View: V, inverse(V) and P, the cascade records, which start {valid, split, depth bias constant,
// depth bias slope}, and the casters' view-projection tables, a pointer per table and cascade.
constexpr u64 ViewMatrix = 0x20;
constexpr u64 ViewInverse = 0x60;
constexpr u64 ViewProjection = 0xa0;
constexpr u64 ViewCascades = 0x400;
constexpr u64 CascadeBytes = 0x110;
constexpr u64 CascadeBiasConstant = 0x08;
constexpr u64 CascadeBiasSlope = 0x0c;
constexpr u64 CascadeViewProjection = 0x90;
constexpr u64 ViewCasterTables = 0x748;
// View: the key light's colour times intensity +0x7b0 and the view-space direction its light
// travels in +0x7c0.
constexpr u64 ViewKeyLight = 0x7b0;
// View: the colour behind everything when there is no sky, inverse(P), the world-space direction of
// the key light's light, the skies, and the rotation from world space to the sky's.
constexpr u64 ViewBackground = 0x8;
constexpr u64 ViewInverseProjection = 0xe0;
constexpr u64 ViewSunTravel = 0x7d0;
constexpr u64 ViewSkies = 0xc80;
constexpr u64 ViewSkyCount = 0xc88;
constexpr u64 ViewSkyRotation = 0xcd0;
// View: the sun's angle and soft edge in degrees and its colour. The clouds' scale, what the second
// layer adds to it, the size their scroll wraps at, their texture scale over that size, and their
// opacity.
constexpr u64 ViewSunSize = 0xad0;
constexpr u64 ViewSunOuter = 0xad4;
constexpr u64 ViewSunColor = 0xad8;
constexpr u64 ViewCloudScale = 0xae4;
constexpr u64 ViewCloudScaleStep = 0xae8;
constexpr u64 ViewCloudSize = 0xaec;
constexpr u64 ViewCloudTexcoord = 0xaf0;
constexpr u64 ViewCloudOpacity = 0xaf8;
constexpr float DegreesToRadians = 0.017453292f;
// A sky starts with the transform of its cube map. The frame graph moves the clouds' scroll on by
// one frame's wind after the capture.
constexpr u64 SkyBytes = 0x70;
constexpr u64 SkyCube = 0x40;
constexpr u64 SkyCloud = 0x50;
constexpr u64 SkyWeight = 0x58;
constexpr u64 FrameGraphCloudScroll = 0x2fb8;
// View: the exposure {stops, adaption range, adaption rate, key value} +0x8a0, the wobble's amount
// +0x8b0, the lens +0x20c, the time +0x1078 (a double), each channel's curve +0xa00 and the curve
// all channels add +0xa54 (7 floats each), the saturation +0xa70.
constexpr u64 ViewExposure = 0x8a0;
constexpr u64 ViewFluctuation = 0x8b0;
constexpr u64 ViewLens = 0x20c;
constexpr u64 ViewTime = 0x1078;
constexpr u64 ViewCurves = 0xa00;
constexpr u64 ViewSaturation = 0xa70;
// View, for the bloom: Low and High are the levels of its bright pass, 4 floats each. Correction is
// the power of depth, then the near and far scales. Feedback is the share of the last frame.
constexpr u64 ViewBloomLow = 0xa74;
constexpr u64 ViewBloomHigh = 0xa84;
constexpr u64 ViewBloomPower = 0xa94;
constexpr u64 ViewBloomCorrection = 0xa98;
constexpr u64 ViewBloomDepths = 0xaa4;
constexpr u64 ViewBloomWidth = 0xab4;
constexpr u64 ViewBloomFeedback = 0xabc;
constexpr u64 ViewBloomColor = 0xac0;
constexpr u64 ViewBloomStrength = 0xacc;
// View, for the fog: the eye in the sky's rotated space, the last frame's time step, the sun's
// strength (FogLight), the clouds' brightness (FogCloud), the noise's frequency, scale and
// attenuation, the cumulus layers (3 floats a field) and the height fog (Puddle).
constexpr u64 ViewRotatedEye = 0x1b0;
constexpr u64 ViewTimeStep = 0x1084;
constexpr u64 ViewSunView = 0x7c0;
constexpr u64 ViewFogDistance = 0x8cc;
constexpr u64 ViewFogLight = 0x8b4;
constexpr u64 ViewFogCloud = 0x8b8;
constexpr u64 ViewFogPhaseAir = 0x8bc;
constexpr u64 ViewFogPhaseCloud = 0x8c0;
constexpr u64 ViewFogExtinction = 0x8c4;
constexpr u64 ViewFogExtinctionDensity = 0x8c8;
constexpr u64 ViewFogNoise = 0x8d0;
constexpr u64 ViewCumulusBase = 0x8e8;
constexpr u64 ViewCumulusHeight = 0x8f4;
constexpr u64 ViewCumulusDensity = 0x900;
constexpr u64 ViewCumulusScale = 0x918;
constexpr u64 ViewFogDarkness = 0x924;
constexpr u64 ViewFogShadow = 0x928;
constexpr u64 ViewFogCloudShadow = 0x92c;
constexpr u64 ViewStratus = 0x930;
constexpr u64 ViewStratusBake = 0x940;
constexpr u64 ViewStratusOffset = 0x95c;
constexpr u64 ViewRegion = 0x968;
constexpr u64 ViewRegionBake = 0x978;
constexpr u64 ViewRegionOffset = 0x994;
constexpr u64 ViewPuddle = 0x9a0;
constexpr u64 ViewFogColor = 0x9a8;
constexpr u64 ViewFogLightColor = 0x9b8;
constexpr u64 ViewFogSpace = 0xd10;
// The frame graph: the noise volumes' texture records +0x3e48 (Perlin) and +0x3f00 (fbm), whose
// +0x28 points at a pointer to their bytes; the noise's offset +0x42cc, the cumulus layers' x and z
// offsets +0x42d8 and +0x42e4, the stratus and region maps' +0x42f0 and +0x42f8; the object at
// +0x3018 holds the cumulus texture objects at +0x91e0.
constexpr std::array<u64, 2> FrameGraphFogNoise{0x3e48, 0x3f00};
constexpr u64 TextureRecordMemory = 0x28;
constexpr u64 FrameGraphFogScroll = 0x42cc;
constexpr u64 FrameGraphCumulusOffsets = 0x42d8;
constexpr u64 FrameGraphLayerOffsets = 0x42f0;
constexpr u64 FrameGraphFogTextures = 0x3018;
constexpr u64 FogCumulusTextures = 0x91e0;
constexpr u32 FogCumulusCount = 4;
// View, for the light: the world's lines measure depth against ViewDepthRange. ViewShadowEnd is the
// split depths' w. The contour's two blends are near and past its fade. ViewOcclusionSelect picks
// the ambient occlusion's program. ViewGradation is three colours of 3 floats.
constexpr u64 ViewProjectionTerms = 0x820;
constexpr u64 ViewPreviousViewProjection = 0x320;
constexpr u64 ViewDepthRange = 0x124;
constexpr u64 ViewSplitDepths = 0x730;
constexpr u64 ViewShadowEnd = 0x73c;
constexpr u64 ViewSpecularFade = 0x830;
constexpr u64 ViewOccluderDirection = 0x7f0;
constexpr u64 ViewContourColor = 0x800;
constexpr u64 ViewContourBlend = 0x838;
constexpr u64 ViewContourDistantBlend = 0x83c;
constexpr u64 ViewContourStart = 0x840;
constexpr u64 ViewContourEnd = 0x844;
constexpr u64 ViewHatching = 0x84c;
constexpr u64 ViewToning = 0x888;
constexpr u64 ViewAmbient = 0x88c;
constexpr u64 ViewOcclusion = 0x894;
constexpr u64 ViewOcclusionSelect = 0x89c;
constexpr u64 ViewGradationStart = 0x9c4;
constexpr u64 ViewGradationEnd = 0x9c8;
constexpr u64 ViewGradation = 0x9cc;
constexpr u64 ViewBackgroundStart = 0x9f0;
constexpr u64 ViewBackgroundEnd = 0x9f4;
constexpr u64 ViewBackgroundIntensity = 0x9f8;
constexpr u64 ViewBackgroundLod = 0x9fc;
constexpr u64 ViewOccluders = 0xc40;
constexpr u64 ViewOccluderCount = 0xc48;
constexpr u64 ViewOccluderMode = 0xc4c;
constexpr u64 ViewAmbientLights = 0xc60;
constexpr u64 ViewAmbientLightCount = 0xc68;
// An ambient light: the texture objects of its two cube maps, and its weight.
constexpr u64 AmbientLightBytes = 0xd0;
constexpr u64 AmbientLightRadiance = 0xb0;
constexpr u64 AmbientLightIrradiance = 0xb8;
constexpr u64 AmbientLightWeight = 0xc4;
// Each cascade record holds world space to its texture coordinates and depth at +0xd0.
constexpr u64 CascadeTexture = 0xd0;
constexpr float MinFadeDistance = 0.0001f;
constexpr float ShadowEndFade = 10.0f;
// The occluders' strength, penumbra and range, and the same in the view's other mode.
constexpr std::array<float, 3> OccluderConstants{0.65f, 5.0f, 1.25f};
constexpr std::array<float, 3> OccluderModeConstants{0.3f, 14.0f, 2.2222223f};
// The frame graph: the hatching's texture object, and the ambient light's spherical harmonics,
// which the game sets from the view's ambient lights after the capture.
constexpr u64 FrameGraphHatching = 0x91b8;
constexpr u64 FrameGraphSh = 0x1f20;
// A G2_BG_Main item: its flags and texture objects. MainGradation is in its vertex constants. Its
// pixel constants are the head of a Scene::Material.
constexpr u64 MainFlags = 0x30;
constexpr u64 MainLayeredColor = 0x40;
constexpr u64 MainNormalMap = 0x48;
constexpr u64 MainLayeredNormal = 0x50;
constexpr u64 MainMask = 0x58;
constexpr u64 MainGradation = 0xc0;
constexpr u64 MainPixelConstantBytes = 0xa0;
constexpr u64 MainPunchThrough = 0x70;
constexpr u32 MainFlagAlpha = 0x2;
constexpr u32 MainFlagCull = 0x4;
constexpr u32 MainFlagNoHatching = 0x10;
constexpr u32 MainFlagGradation = 0x40;
// A G2_BG_Layer item: flags and gradation as G2_BG_Main's, the texture objects of its four colour
// maps and four normal maps, and pixel constants as Scene::LayerMaterial's.
constexpr u64 LayerColorMaps = 0x48;
constexpr u64 LayerNormalMaps = 0x68;
constexpr u64 LayerPunchThrough = 0x134;
// A G2_CH_Main item: its texture objects, and in its vertex constants the normal bend's point, and
// its range then its bias.
constexpr u64 CharacterNormalMap = 0x38;
constexpr u64 CharacterReflection = 0x40;
constexpr u64 CharacterDetail = 0x48;
constexpr u64 CharacterBendPosition = 0x140;
constexpr u64 CharacterBend = 0x1c8;
// The game's Composite pass takes these from a view's values.
constexpr u32 CurveKnots = 7;
constexpr float LensOutwardScale = 1.3f;
constexpr float LensOutwardShape = 1.4281480f; // tan(55 degrees)
constexpr float LensInwardBend = 6.0f;
// The game's adaption rate counts seconds at 30 frames per second.
constexpr float AdaptionFrame = 1.0f / 30.0f;
// The game moves a bloom level that equals its start up by this, and so the blur's width range.
constexpr float BloomLevelStep = 1.0f / 255.0f;
constexpr float BloomWidthStep = 0.0001f;
// The game's SSAO scales the view's strength by this (FUN_0142ec00).
constexpr float OcclusionScale = 0.0863267f;
// The fog's jitter clocks run on the time step and start again past this.
constexpr float FogClockWrap = 10.0f;
constexpr u64 CasterTableBytes = 0x18;
// Shadow caster items. Flags: 0x08 culls back faces, 0x10 and 0x20 pick a view-projection table.
// Alpha-tested casters hold pixel constants {alpha reference or -1, fade or -1} and a texture
// object. A category's range overrides the submesh's.
constexpr u64 CasterFlags = 0x4;
constexpr u64 CasterMask = 0x5;
constexpr u64 CasterWorld = 0x30;
// A field a category does not have.
constexpr u64 None = ~0ull;
struct CasterCategory {
    u32 index;
    u64 range;
    u64 constants;
    u64 texture;
};
constexpr std::array<CasterCategory, 2> CasterCategories{{
    {0, 0x38, None, None}, // FUN_0141c510
    {2, 0x48, 0x38, 0x40}, // FUN_0141c9b0: alpha-tested
}};
// Item: its vertex buffer object is the shape's, or a deformed copy the game's compute writes each
// frame. The skin's is in the shape's skin object, the index buffer object in the shape, and the
// palette holds 3x4 matrices.
constexpr u64 ItemBones = 0x06;
constexpr u64 ItemSubmesh = 0x08;
constexpr u64 ItemVertexBuffer = 0x10;
constexpr u64 ItemSkin = 0x18;
constexpr u64 ItemIndexBuffer = 0x20;
constexpr u64 ItemPalette = 0x28;
constexpr u64 BoneBytes = 48;
// Submesh: first index in the shape's indices +0x20, range count +0x1e, first range +0x40.
constexpr u64 SubmeshFirstIndex = 0x20;
constexpr u64 SubmeshRanges = 0x1e;
constexpr u64 SubmeshRange = 0x40;

// The opaque mesh categories. Each item holds its vertex constants, which start with WorldView
// and WorldViewProj, its colour texture object and its pixel constants; the pixel constants hold
// the colour scale and the colour texture coordinate transform (offset xy, repeat zw).
struct Category {
    u32 index;
    u64 constants;
    u64 texture;
    u64 material;
    u64 color_scale;
    u64 texcoord_transform;
    u64 decal = None;
    bool main_material = false;
    bool character = false;
    bool interior = false;
    bool layers = false;
    bool glass = false;
    bool self_translucent = false;
    bool gem = false;
    bool lambert = false;
    bool vision = false;
    bool glow = false;
    bool rooms = false;
};
// G2_BG_Main
constexpr Category MainCategory{.index = 15,
                                .constants = 0x60,
                                .texture = 0x38,
                                .material = 0x68,
                                .color_scale = 0x00,
                                .texcoord_transform = 0x20,
                                .main_material = true};
// The world's other opaque categories, drawn into the surfaces after G2_BG_Main.
constexpr std::array<Category, 6> WorldCategories{{
    // BG layer
    {.index = 16,
     .constants = 0x38,
     .texture = 0x48,
     .material = 0x40,
     .color_scale = 0x80,
     .texcoord_transform = 0x00,
     .layers = true},
    // BG single
    {.index = 17,
     .constants = 0x38,
     .texture = 0x48,
     .material = 0x40,
     .color_scale = 0x00,
     .texcoord_transform = None},
    // BG gem
    {.index = 19,
     .constants = 0x38,
     .texture = 0x48,
     .material = 0x40,
     .color_scale = None,
     .texcoord_transform = None,
     .gem = true},
    // BG interior
    {.index = 21,
     .constants = 0x38,
     .texture = 0x48,
     .material = 0x40,
     .color_scale = 0x00,
     .texcoord_transform = None,
     .rooms = true},
    // BG vein
    {.index = 22,
     .constants = 0x38,
     .texture = 0x48,
     .material = 0x40,
     .color_scale = 0x30,
     .texcoord_transform = 0x00},
    // Far: untextured
    {.index = 23,
     .constants = 0x30,
     .texture = None,
     .material = None,
     .color_scale = None,
     .texcoord_transform = None},
}};
// G2_CH_Main: colour texture t1, decal texture t6.
constexpr Category CharacterCategory{.index = 8,
                                     .constants = 0x68,
                                     .texture = 0x30,
                                     .material = 0x70,
                                     .color_scale = 0xa0,
                                     .texcoord_transform = None,
                                     .decal = 0x50,
                                     .character = true};
// The characters' glow, which the bloom adds: a G2_CH_Main item whose glow at +0x78, sRGB, is the
// blend constant for red, green and blue.
constexpr Category CharacterGlowCategory{.index = 9,
                                         .constants = 0x68,
                                         .texture = 0x30,
                                         .material = 0x70,
                                         .color_scale = 0xa0,
                                         .texcoord_transform = None,
                                         .decal = 0x50,
                                         .character = true,
                                         .glow = true};
constexpr u64 CharacterGlow = 0x78;
// G2_CH_Interior: its vertex constants are World and WorldViewProj. It has two cube maps.
constexpr Category InteriorCategory{.index = 13,
                                    .constants = 0x40,
                                    .texture = None,
                                    .material = 0x48,
                                    .color_scale = None,
                                    .texcoord_transform = None,
                                    .interior = true};
constexpr u64 InteriorCube0 = 0x30;
constexpr u64 InteriorCube1 = 0x38;
constexpr u64 InteriorPixelBytes = 0xb0;
// opaque/Lambert, static and skinned: its vertex constants are WorldViewProj and the three
// ShadowProj; its pixel constants are the key light's direction in the model's space and the
// colour scale.
constexpr Category LambertCategory{.index = 4,
                                   .constants = 0x38,
                                   .texture = 0x30,
                                   .material = 0x40,
                                   .color_scale = 0x10,
                                   .texcoord_transform = None,
                                   .lambert = true};
constexpr Category LambertSkinnedCategory{.index = 5,
                                          .constants = 0x38,
                                          .texture = 0x30,
                                          .material = 0x40,
                                          .color_scale = 0x10,
                                          .texcoord_transform = None,
                                          .lambert = true};
constexpr u64 LambertPixelBytes = 0x20;
// opaque/G2_BG_Vision, a television's screen: its vertex constants are WorldView and WorldViewProj.
// The item holds the texture object its movie last gave the screen, and the damage map and overlay
// with the ones that replace them.
constexpr Category VisionCategory{.index = 24,
                                  .constants = 0x70,
                                  .texture = None,
                                  .material = 0x78,
                                  .color_scale = None,
                                  .texcoord_transform = None,
                                  .vision = true};
// The televisions' glow, which the bloom adds: a Vision item with the glow at +0x80, sRGB.
constexpr Category VisionGlowCategory{.index = 25,
                                      .constants = 0x70,
                                      .texture = None,
                                      .material = 0x78,
                                      .color_scale = None,
                                      .texcoord_transform = None,
                                      .vision = true,
                                      .glow = true};
constexpr u64 VisionGlow = 0x80;
constexpr u32 VisionGlowWord = 9;
constexpr u64 VisionTime = 0x38;
constexpr u64 VisionSource = 0x40;
constexpr u64 VisionScreen = 0x48;
constexpr u64 VisionDamage = 0x50;
constexpr u64 VisionDamageNext = 0x58;
constexpr u64 VisionOverlay = 0x60;
constexpr u64 VisionOverlayNext = 0x68;
constexpr u64 VisionPixelBytes = 0x30;
// The source a screen's item points to holds the movie player: ready when its byte at +0x78 is
// set, with the texture object of its last frame at +0x90.
constexpr u64 PlayerReady = 0x78;
constexpr u64 PlayerTexture = 0x90;
// A screen's item with a negative int at +0x30 shows a movie: the item's draw callback
// FUN_014092a0 calls the player's update, its virtual function at +0xa8, FUN_01519400.
constexpr u64 VisionUpdates = 0x30;
constexpr u64 PlayerUpdate = 0xa8;
using PlayerUpdateFunction = u8 PS4_SYSV_ABI (*)(VAddr player);
// The overlay's scroll per unit of time, x then y, DAT_01f0c700.
constexpr u64 VisionScroll = 0x1f0c700 - Hooks::CodeBase;
// The vertex program flips the texture's v.
constexpr std::array<float, 4> VisionTexcoord{0.0f, 1.0f, 1.0f, -1.0f};
// A texture object's memory, width and height, and T#; the word at +0x3c, the T#'s fourth, is
// negative for an image.
constexpr u64 TextureObjectMemory = 0x08;
constexpr u64 TextureObjectWidth = 0x14;
constexpr u64 TextureObjectHeight = 0x16;
constexpr u64 TextureObjectSharp = 0x30;
constexpr u64 TextureObjectSharpType = 0x3c;
// G2_BG_Gem: the texture objects of its colour and normal maps, and its pixel constants, whose
// last word is the screen door's threshold.
constexpr u64 GemColorMap = 0x48;
constexpr u64 GemNormalMap = 0x50;
constexpr u64 GemPixelBytes = 0x60;
constexpr u64 GemPunchThrough = 0x50;
// G2_BG_Interior, the rooms behind a building's windows: the texture objects after its colour
// texture, the screen door's threshold, its pixel constants' last word, and the eye in the model's
// space in its vertex constants.
constexpr u64 RoomsNormalMap = 0x50;
constexpr u64 RoomsCubeMap = 0x58;
constexpr u64 RoomsPlaneMap = 0x60;
constexpr u64 RoomsPixelBytes = 0x50;
constexpr u64 RoomsPunchThrough = 0x4c;
constexpr u64 RoomsEye = 0xc0;
// G2_CH_Contour: the constants of its vertex, geometry and pixel programs. The submesh holds the
// range of its adjacency indices at +0x50, when it has more than 2 ranges.
// G2_BG_Glass: normal map, and the pixel constants whole.
constexpr Category GlassCategory{.index = 18,
                                 .constants = 0x38,
                                 .texture = 0x48,
                                 .material = 0x40,
                                 .color_scale = None,
                                 .texcoord_transform = None,
                                 .glass = true};
// SelfTranslucent: its vertex constants are WorldViewProj and the distance to move the skin along
// its normal; its pixel constants are one colour.
constexpr Category SelfTranslucentCategory{.index = 10,
                                           .constants = 0x38,
                                           .texture = None,
                                           .material = 0x40,
                                           .color_scale = 0x00,
                                           .texcoord_transform = None,
                                           .self_translucent = true};
constexpr u64 SelfTranslucentStencil = 0x30;
// G2_EF_Main: the game draws these items from sorted lists of the view, whose entries hold the
// item's key, a group at +4, an id at +6 and a depth at +8. An item's depth mode is the top bits of
// a byte.
constexpr u64 ViewEffectLists = 0xd58;
constexpr u64 ViewEffectListBytes = 0x20;
constexpr u64 EffectEntryBytes = 12;
constexpr u32 EffectCategory = 26;
constexpr u32 ItemKeyCategoryShift = 26;
constexpr u32 ItemKeyOffsetMask = 0x3fffff;
constexpr u32 ItemKeyOffsetShift = 6;
constexpr u64 EffectDisplacement = 0x30;
constexpr u64 EffectColorMaps = 0x38;
constexpr u64 EffectVertexConstants = 0x58;
constexpr u64 EffectPixelConstants = 0x60;
constexpr u64 EffectBlendMode = 0x68;
constexpr u64 EffectDepthMode = 0x6a;
constexpr u32 EffectBlendModes = 8;
constexpr u32 EffectDepthModeShift = 5;
// The pixel constants' word that counts point lights, and those of the four layers' blend
// methods, one of which refracts the scene's copy.
constexpr u32 EffectPointLightsWord = 0x110 / 4;
constexpr u32 EffectBlendMethodWord = 4;
constexpr u32 EffectLayers = 4;
constexpr u32 EffectBackgroundMethod = 16;
// The pixel constants' flags, and what a plain material keeps to (PlainEffect): neither flag, its
// layers, and colour methods up to the last or the shift of the texture coordinates.
constexpr u32 EffectFlagsWord = 67;
constexpr u32 EffectLitFlag = 0x20;
constexpr u32 EffectFresnelFlag = 0x200;
constexpr u32 PlainEffectLayers = 2;
constexpr u32 EffectLastColorMethod = 12;
constexpr u32 EffectShiftMethod = 18;
// G2_BG_Water. WaterMaps are in the order of the program's slots. An item's draw callback writes
// the count of point lights and the view's water barriers into its pixel constants.
constexpr u32 WaterCategory = 32;
constexpr u64 WaterDisplacement = 0x30;
constexpr std::array<u64, 5> WaterMaps{0x48, 0x50, 0x58, 0x38, 0x40};
constexpr u64 WaterVertexConstants = 0x60;
constexpr u64 WaterPixelConstants = 0x68;
constexpr u32 WaterPointLightsWord = 0xfc / 4;
constexpr u32 WaterBarrierCountWord = 0x1cc / 4;
constexpr u32 WaterBarrierWord = 0x1d0 / 4;
constexpr u64 WaterBarrierBytes = 0x20;
constexpr u32 WaterMaxBarriers = 2;
constexpr u64 ViewWaterBarrierCount = 0x1088;
constexpr u64 ViewWaterBarriers = 0x1090;
// G2_BG_Metaball. A sphere is centre and radius. An item's draw writes into its vertex constants up
// to six spheres of the category's other items closer than the two radii plus 4, each as its centre
// and 1 / (radius + 4), and their count.
constexpr u32 MetaballCategory = 20;
constexpr u64 MetaballSphere = 0x40;
constexpr u64 MetaballVertexConstants = 0x50;
constexpr u64 MetaballPixelConstants = 0x58;
constexpr u64 MetaballDisplacement = 0x60;
constexpr u32 MetaballNeighbourWord = 0x110 / 4;
constexpr u32 MetaballNeighbourCountWord = 0x170 / 4;
constexpr u32 MetaballNeighbours = 6;
constexpr float MetaballReach = 4.0f;
// opaque/G2_EN, the enemies. A body holds its pixel program's t1, t2, t4, t5 and t6, and a boss
// variant also t8 and t9. Its draw sets the pixel constants' ambient light from the frame graph and
// their count of point lights from the view. A core holds t1 and t2.
constexpr u32 EnemyCategory = 27;
constexpr std::array<u64, 7> EnemyMaps{0x30, 0x38, 0x40, 0x48, 0x58, 0x60, 0x68};
constexpr size_t EnemyBodyMaps = 5;
constexpr u64 EnemyDisplacement = 0x50;
constexpr u64 EnemyVertexConstants = 0x70;
constexpr u64 EnemyPixelConstants = 0x78;
constexpr u64 EnemyVariant = 0x80;
constexpr u64 EnemyVertexBytes = 0x110;
constexpr u64 EnemyPixelBytes = 0x1f0;
constexpr u32 EnemyShWord = 0x30 / 4;
constexpr u64 EnemyShBytes = 0x70;
constexpr u32 EnemyPointLightsWord = 0xac / 4;
constexpr u32 EnemyCoreCategory = 33;
constexpr std::array<u64, 2> EnemyCoreMaps{0x30, 0x38};
constexpr u64 EnemyCoreVertexConstants = 0x40;
constexpr u64 EnemyCorePixelConstants = 0x48;
constexpr u64 EnemyCoreSkinned = 0x50;
constexpr u64 EnemyCoreVertexBytes = 0x90;
constexpr u64 EnemyCorePixelBytes = 0x70;
// SelfTranslucent draws the cores again, with the core's callback.
constexpr u32 EnemySelfTranslucentCoreCategory = 35;
// G_BG_ENCore draws the cores again after the sky, with their fields and u_f4Alpha's constants,
// which follow the core's pixel constants in the draw.
constexpr u32 EnemyCoreAlphaCategory = 34;
constexpr u64 EnemyCoreAlpha = 0x58;
constexpr u64 EnemyCoreAlphaBytes = 0x10;
constexpr u32 LoggedEnemyItems = 2;
// G_CH_Glass: the maps are its pixel program's t0, t1 and t2.
constexpr u32 CharacterGlassCategory = 12;
constexpr std::array<u64, 3> CharacterGlassMaps{0x48, 0x50, 0x58};
constexpr u64 CharacterGlassBlend = 0x34;
constexpr u64 CharacterGlassVertexConstants = 0x38;
constexpr u64 CharacterGlassPixelConstants = 0x40;
constexpr u64 CharacterGlassVertexBytes = 0x140;
constexpr u64 CharacterGlassPixelBytes = 0x70;
constexpr u32 CharacterGlassBlendModes = 8;
constexpr u32 ContourCategory = 11;
constexpr u64 ContourVertexConstants = 0x30;
constexpr u64 ContourGeometryConstants = 0x38;
constexpr u64 ContourPixelConstants = 0x40;
constexpr u64 SubmeshAdjacencyRange = 0x50;
constexpr u32 ContourMinRanges = 3;
// Branch leaves, drawn as patches of three. Hull constants: {segments, leaves}. Domain: {WVP, the
// last frame's WVP, World, VP, direction, twist, width, gravity, length}. Pixel: {tip colour, base
// colour, alpha reference, translucency, roughness, metallic, screen door}. Leaf shadow items hold
// the casters' mask, and {alpha reference, screen door} as pixel constants.
constexpr u32 LeafCategory = 29;
constexpr u32 LeafShadowCategory = 30;
constexpr u64 LeafTexture = 0x30;
constexpr u64 LeafHullConstants = 0x38;
constexpr u64 LeafDomainConstants = 0x40;
constexpr u64 LeafPixelConstants = 0x48;
constexpr u64 LeafVertexCount = 0x50;
constexpr u64 LeafWorld = 0x80;
constexpr u64 LeafShape = 0x100;
constexpr u64 LeafPixelValues = 0x20;
constexpr u64 LeafShadowWorld = 0x40;
constexpr u64 LeafShadowShape = 0xc0;
constexpr u32 LeafShapeValues = 5;
constexpr u32 LeafPixelCount = 5;
// Grass, deformer kind 5: a record holds its shape, the indirect arguments object it shares with
// its item, and its kernel's constants, which start with World and its inverse.
constexpr u32 KindGrass = 5;
constexpr u64 GrassRecordShape = 0x38;
constexpr u64 GrassRecordArguments = 0x50;
constexpr u64 GrassRecordConstants = 0x58;
constexpr u64 GrassExtraForce = 0x100;
constexpr u64 GrassVertexCount = 0x110;
constexpr u64 GrassClipRange = 0x118;
constexpr u64 GrassShapeValues = 0x124;
constexpr u32 GrassShapeValueCount = 7;
constexpr u32 GrassVertexBytes = 32;
constexpr u32 GrassGroupSize = 64;
// The game advances an instance's wind while it moves faster than this.
constexpr float GrassMovingForce = 1.5f;
constexpr float FullTurn = 6.2831855f;
// A grass item. Geometry constants: {WVP, the last frame's WVP, eye, width}. Pixel: {tip colour,
// root colour, alpha reference, translucency, roughness, metallic, screen door, normal scale}.
constexpr u32 GrassCategory = 31;
constexpr u64 GrassArguments = 0x30;
constexpr u64 GrassColor = 0x38;
constexpr u64 GrassNormal = 0x40;
constexpr u64 GrassGeometryConstants = 0x48;
constexpr u64 GrassPixelConstants = 0x50;
constexpr u64 GrassEye = 0x80;
constexpr u64 GrassWidth = 0x90;
constexpr u64 GrassPixelValues = 0x20;
constexpr u32 GrassPixelCount = 6;
constexpr u32 PatchVertices = 3;
constexpr u32 QuadVertices = 6;
// Branch, deformer kind 4: its kernel's constants hold World, its inverse and WVP, the sway's
// cycle, the clip depth's scale to the effector grid and the vertex count.
constexpr u32 KindBranch = 4;
constexpr u64 BranchOutput = 0x10;
constexpr u64 BranchShape = 0x38;
constexpr u64 BranchConstants = 0x48;
constexpr u64 BranchCycle = 0xc0;
constexpr u64 BranchClusterScale = 0xc4;
constexpr u64 BranchVertexCount = 0xcc;
constexpr u32 BranchVertexBytes = 16;
constexpr u32 BranchStateBytes = 12;
constexpr u32 BranchGroupSize = 64;
// The literal operands of the Branch kernel's program at 0x1c1a8d0, as in Scene::BranchTiming.
constexpr u64 BranchSteadyPhase = 0x1c1b134 - Hooks::CodeBase;
constexpr u64 BranchShakenPhase = 0x1c1b15c - Hooks::CodeBase;
constexpr u64 BranchStartPhase = 0x1c1b1a0 - Hooks::CodeBase;
constexpr u64 BranchShakeFrames = 0x1c1b1a8 - Hooks::CodeBase;
constexpr u32 PositionFloat = 3;
constexpr u32 PositionHalfFloat = 7;
// A branch ribbon item: texture, hull and domain constants as a leaf item's. Hull: segments first.
// Domain, from BranchEye: eye, texture range, tip and root colours, tip and root widths. Pixel:
// {alpha reference, translucency, roughness, metallic, screen door}.
constexpr u32 BranchCategory = 28;
constexpr u64 BranchPixelConstants = 0x50;
constexpr u64 BranchItemVertexCount = 0x58;
constexpr u64 BranchEye = 0x80;
constexpr u64 BranchWidths = 0xc0;
constexpr u32 BranchPixelCount = 5;
// The view's decals of the world. A record starts with its box to world. WorldDecalScales is the
// scales and then the texture transforms of its colour and normal maps.
constexpr u64 ViewWorldDecals = 0xc20;
constexpr u64 ViewWorldDecalCount = 0xc28;
constexpr u64 WorldDecalBytes = 0xb0;
constexpr u64 WorldDecalColor = 0x40;
constexpr u64 WorldDecalNormal = 0x48;
constexpr u64 WorldDecalScales = 0x50;
constexpr u64 WorldDecalRoughness = 0x90;
constexpr u64 WorldDecalMetallic = 0x94;
constexpr u64 WorldDecalParallax = 0x98;
constexpr u64 WorldDecalTranslucency = 0x9c;
// The game's Decal pass scales a record's parallax depth by this.
constexpr float WorldDecalParallaxScale = 0.3f;
// CH_Main's vertex constants hold the decals' positions and targets, then their scales, which are
// 0 when a material has no decals. Its pixel constants hold GradationColor and the alpha step flag.
constexpr u64 DecalPositions = 0x150;
constexpr u64 DecalScales = 0x1b0;
constexpr u64 DecalConstantBytes =
    sizeof(Scene::Decal::positions) + sizeof(Scene::Decal::targets) + sizeof(Scene::Decal::scales);
constexpr u64 GradationColor = 0xb0;
constexpr u64 AlphaStepFlag = 0x1fc;
constexpr std::array<float, 4> NoScale{1.0f, 1.0f, 1.0f, 1.0f};
constexpr std::array<float, 4> NoTransform{0.0f, 0.0f, 1.0f, 1.0f};
constexpr u64 MatrixBytes = 64;

// The frame rate patches' count of frames in a row near their frame rate: from the eighth, a step
// near the frame rate's is made exactly the frame rate's.
constexpr u64 NearFrames = 0x1f7c6d8 - Hooks::CodeBase;

// The view's target for the world's picture; the back buffer when 0.
constexpr u64 ViewWorldTarget = 0xfe0;

} // namespace Gr2Port::Capture
