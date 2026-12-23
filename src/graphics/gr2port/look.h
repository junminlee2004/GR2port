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

// The passes that give a frame GR2's look, on the render thread: the sky, the exposure's meter, the
// bloom, and the game's Tonemap, Antialias and Composite programs.
// The scene's alpha is the game's stencil bit 3: 1 keeps a pixel in the antialias history.
namespace Gr2Port::Look {

inline constexpr vk::Format SceneFormat = vk::Format::eR16G16B16A16Sfloat;

/// The bloom's images are the scene's size over this.
inline constexpr u32 BloomDivisor = 4;

/// The game's glow blend: the draws add their colour, the blend constant already in it, and write
/// their alpha, which picks the blur's kernel.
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
/// the draws mark their texels for the bloom's blur with a negative alpha.
using GlowDraws = std::function<void(vk::CommandBuffer cmd, vk::Extent2D extent, bool list)>;

/// After Textures::Start: creates the pipelines and the meter. depth_format is the scene's.
bool Start(const Device& device, Memory& memory, vk::Format depth_format);

/// Render thread, after the device is lost and before Start runs again: drops the lost device's
/// images and picture pipelines unmade; the next frame clears the meter and fills the decode image.
void DeviceGone();

/// Render thread, between frames: whether the bloom and the antialiasing run, and how strongly
/// the upscaled picture is sharpened, in percent.
void Choose(bool bloom, bool antialiasing, u32 sharpening);

/// With the GPU idle: creates the scene's colour image at extent.
bool MakeScene(vk::Extent2D extent);

/// With the GPU idle, after MakeScene and the upscaler's Resize: creates the bloom's images, the
/// toned scene in lender's memory, the antialias images for output and the pipelines for
/// picture_format. The bloom reads depth, and for Motion Warp the characters' character_depth.
bool Resize(vk::Extent2D extent, vk::Extent2D output, vk::Format picture_format,
            vk::ImageView depth, vk::ImageView character_depth, const Image& lender);

vk::Image SceneImage();
vk::ImageView SceneView();

/// The address of the meter's state, whose exposure the tonemap uses (scene.glsl's Meter).
u64 MeterAddress();

/// The bloom this frame's tonemap adds, in the shader read layout until the next frame's bloom.
vk::ImageView BloomView();

/// What the Character list and the enemies change of that bloom, which Motion Warp moves with them:
/// the bloom less the world's own without them. In the shader read layout until the next frame's
/// bloom; null when the last bloom kept none apart.
vk::ImageView ListBloomView();

/// Whether the picture is the antialiased frame scaled to another size (resample.comp).
bool Resampled();

/// Before the frame's passes: the frame draws at extent, in the top left of the scene's images
/// (DynamicResolution). Writes extent into the grade of the packet at packet.
void SetFrameExtent(vk::Extent2D extent, u8* packet);

/// Inside the scene's rendering, after its opaque draws: draws the sky where nothing is drawn yet.
void RecordSky(vk::CommandBuffer cmd, u64 packet_address);

/// After the scene's rendering, with its colour readable and before RecordBloom: measures it and
/// sets the exposure, or leaves both to RecordBloom, whose bright pass can read the meter's pixels.
/// bloom is the header's bloom flags.
void RecordMeter(vk::CommandBuffer cmd, u32 bloom, u64 packet_address);

/// Outside rendering, with the scene's colour and depth readable: draws the game's bloom when the
/// header's flags say it runs, with the glow draws of the packet in scene ring slot slot. If list
/// is true, which needs FrameGeneration::CopyBehind, keeps the characters' part (ListBloomView).
void RecordBloom(vk::CommandBuffer cmd, const Scene::Header& header, u64 packet_address, u32 slot,
                 const GlowDraws& character_glow, bool list);

/// Outside rendering, after the bloom: tonemaps the scene and runs the game's antialias program.
/// packet holds the bytes at packet_address. If hdr is true, the HDR Composite can read the toned
/// scene. world is the composite's target size: at the picture's, it may tone the scene itself.
void RecordAntialias(vk::CommandBuffer cmd, u64 packet_address, const u8* packet, bool hdr,
                     vk::Extent2D world);

/// After RecordAntialias: whether this frame's RecordComposite can write a second attachment too.
bool WritesHudless();

/// Inside the picture's rendering, after RecordAntialias: draws the picture over extent. peak is 0
/// for SDR, else the highlights' peak in paper whites, with the gain image as second attachment. If
/// hudless is true, which needs WritesHudless, the SDR picture goes into a second attachment too.
void RecordComposite(vk::CommandBuffer cmd, u64 packet_address, const u8* packet,
                     vk::Extent2D extent, float peak, bool hudless);

/// Outside rendering, once per report: logs the frame's look and the meter's last read state, and
/// starts the next read.
void LogAndReadMeter(vk::CommandBuffer cmd, const u8* packet);

} // namespace Gr2Port::Look
