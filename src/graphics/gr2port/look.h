// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/scene.h"

namespace Gr2Port {
class Memory;
struct Image;
} // namespace Gr2Port

// The passes that give a frame GR2's look, on the render thread: the sky behind the scene, the
// meter that sets the exposure, the bloom, and the game's Tonemap, Antialias and Composite
// programs, which turn the scene's HDR colour into the picture.
//
// The scene's alpha stands for the game's stencil bit 3, which keeps a pixel in the antialias
// program's history: the world and the sky write 1, the passes that clear the bit write 0.
namespace Gr2Port::Look {

inline constexpr vk::Format SceneFormat = vk::Format::eR16G16B16A16Sfloat;

/// The bloom's images are the scene's size over this.
inline constexpr u32 BloomDivisor = 4;

/// The game's glow blend, colour (constant, one) and alpha (one, zero): the glow draws add their
/// colour, the blend constant already in it, and write their alpha, which picks the blur's kernel.
inline constexpr vk::PipelineColorBlendAttachmentState GlowBlend{
    .blendEnable = true,
    .srcColorBlendFactor = vk::BlendFactor::eOne,
    .dstColorBlendFactor = vk::BlendFactor::eOne,
    .colorBlendOp = vk::BlendOp::eAdd,
    .srcAlphaBlendFactor = vk::BlendFactor::eOne,
    .dstAlphaBlendFactor = vk::BlendFactor::eZero,
    .alphaBlendOp = vk::BlendOp::eAdd,
    .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                      vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA,
};

/// Inside the glow's rendering, at the bloom's extent: draws the characters' glow. If list is true,
/// the draws mark their texels as the characters' for the bloom's blur, with a negative alpha.
using GlowDraws = std::function<void(vk::CommandBuffer cmd, vk::Extent2D extent, bool list)>;

/// After Textures::Start: creates the pipelines and the meter. depth_format is the scene's.
bool Start(const Device& device, Memory& memory, vk::Format depth_format);

/// Render thread, after the device is lost and before Start runs again on a new one: drops the
/// images and picture pipelines of the lost device unmade, for Resize to make new ones, and has the
/// first frame clear the new meter and fill the new decode image.
void DeviceGone();

/// Render thread, between frames: whether the bloom and the antialiasing run, and how strongly
/// the upscaled picture is sharpened, in percent.
void Choose(bool bloom, bool antialiasing, u32 sharpening);

/// With the GPU idle: creates the scene's colour image at extent.
bool MakeScene(vk::Extent2D extent);

/// With the GPU idle, after MakeScene: creates the bloom's images, the toned scene in lender's
/// memory, the antialias images at output and the pipeline for picture_format. The bloom reads
/// depth, and for Motion Warp character_depth, the characters' depth; output differs from extent
/// only with an upscaler, after its Resize.
bool Resize(vk::Extent2D extent, vk::Extent2D output, vk::Format picture_format,
            vk::ImageView depth, vk::ImageView character_depth, const Image& lender);

vk::Image SceneImage();
vk::ImageView SceneView();

/// The address of the meter's state, whose exposure the tonemap uses (scene.glsl's Meter).
u64 MeterAddress();

/// The bloom this frame's tonemap adds, in the shader read layout until the next frame's bloom.
vk::ImageView BloomView();

/// What the Character list and the enemies change of that bloom, where they show and where their
/// glow draws: the bloom less the world's own without them, their light less the light of the
/// world they hide. In the shader read layout until the next frame's bloom: Motion Warp moves it
/// with them. Null when the last bloom kept none apart.
vk::ImageView ListBloomView();

/// Whether the picture is the antialiased frame scaled to another size (resample.comp).
bool Resampled();

/// Before the frame's passes: the frame draws at extent, in the top left of the scene's images
/// (DynamicResolution). Writes the frame's size into the grade of the packet at packet.
void SetFrameExtent(vk::Extent2D extent, u8* packet);

/// Inside the scene's rendering, after its opaque draws: draws the sky where nothing is drawn yet.
void RecordSky(vk::CommandBuffer cmd, u64 packet_address);

/// After the scene's rendering, with the scene's colour readable and before RecordBloom: measures
/// it and sets the exposure, or leaves both to RecordBloom where the bright pass of the header's
/// bloom flags bloom reads the meter's pixels.
void RecordMeter(vk::CommandBuffer cmd, u32 bloom, u64 packet_address);

/// Outside rendering, with the scene's colour and depth readable: draws the game's bloom when the
/// header's bloom flags say it runs, with the glow draws of the packet at packet_address, in scene
/// ring slot slot, and the characters' glow by character_glow. If list is true, the bloom keeps
/// what the characters change of it apart too (ListBloomView): the frame copied the world behind
/// them for Motion Warp (FrameGeneration::CopyBehind).
void RecordBloom(vk::CommandBuffer cmd, const Scene::Header& header, u64 packet_address, u32 slot,
                 const GlowDraws& character_glow, bool list);

/// Outside rendering, with the scene's colour readable, after the bloom: tonemaps the scene and
/// runs the game's antialias program on the result. If hdr is true, the HDR Composite may read the
/// toned scene, which is then kept. packet holds the bytes at packet_address. world is the size of
/// the composite's target; a composite that fills a picture-sized target may tone the scene itself.
void RecordAntialias(vk::CommandBuffer cmd, u64 packet_address, const u8* packet, bool hdr,
                     vk::Extent2D world);

/// After RecordAntialias: whether this frame's RecordComposite can write a second attachment too.
bool WritesHudless();

/// Inside the picture's rendering, after RecordAntialias: draws the picture, which fills extent.
/// packet holds the bytes at packet_address, whose curve knots the experimental speedups push.
/// peak is 0 for the SDR Composite. Above 0, the rendering has the gain image as its second
/// attachment, and the HDR picture's highlights reach peak, in paper whites. If hudless is true,
/// which needs WritesHudless, the SDR picture goes into the rendering's second attachment too.
void RecordComposite(vk::CommandBuffer cmd, u64 packet_address, const u8* packet,
                     vk::Extent2D extent, float peak, bool hudless);

/// Outside rendering, once per report: logs the frame's look and the meter's last read state, and
/// reads the state again.
void LogAndReadMeter(vk::CommandBuffer cmd, const u8* packet);

} // namespace Gr2Port::Look
