// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/scene.h"

namespace Gr2Port {
class Memory;
struct Image;
} // namespace Gr2Port

// The game's screen drawing, on the render thread: an image for each of the game's targets, which
// include its back buffers, the screen draws into them, and the frame's back buffer on the window.
namespace Gr2Port::Ui {

/// The format of the game's targets. The game's Composite program encodes sRGB itself.
inline constexpr vk::Format TargetFormat = vk::Format::eR8G8B8A8Unorm;
/// The format of the gain image beside the back buffer: the world's colour as Composite drew it,
/// and in alpha the factor that takes its light to the HDR picture's.
inline constexpr vk::Format GainFormat = vk::Format::eR16G16B16A16Sfloat;

/// After Textures::Start: creates the samplers.
bool Start(const Device& device, Memory& memory);

/// Render thread, after the device is lost and before Start runs again on a new one: forgets the
/// lost device's images and pipelines, which Prepare and the frames' draws make again.
void DeviceGone();

/// After Start: whether the screen drawing keeps its 16:9 shape in the middle of the screen.
/// Otherwise a screen that is not 16:9 stretches it.
bool FitsScreen();

/// With the GPU idle: creates the pipelines that draw the back buffer on the window. hdr_white is 0
/// for an SDR window, else the paper white in units of 10000 nits. turn is the window's images'.
bool Resize(vk::Format window_format, float hdr_white, Turn turn);

/// Outside rendering, before the frame's other calls here: creates the images of new targets and
/// copies the textures that change each frame again.
void Prepare(vk::CommandBuffer cmd, const Scene::Header& header, const u8* packet, u64 frame);

/// Outside rendering: begins a rendering into the world's target and returns its size, 0 by 0 when
/// it has no image. The second attachment is the gain image if hdr is true and the target is the
/// back buffer, else hudless if it is not null, which needs an SDR window and WorldAlone.
vk::Extent2D BeginWorld(vk::CommandBuffer cmd, const Scene::Header& header, bool hdr,
                        vk::ImageView hudless);

/// Whether the world's picture goes straight into the back buffer of an SDR window and no run
/// before end changes it there, so that it is the picture without the HUD when end is HudRun.
bool WorldAlone(const Scene::Header& header, const u8* packet, u64 address, u32 end);

/// Ends the rendering BeginWorld began and leaves the target for shaders to read.
void EndWorld(vk::CommandBuffer cmd);

/// Whether this frame's world went into the back buffer with its gain image, which the HDR window's
/// present reads.
bool WorldGain();

/// A target's size, 0 by 0 when the renderer has no image for it.
vk::Extent2D TargetExtent(u32 target);

/// The size BeginWorld will give for the frame's world: its target's size as the game gives it,
/// which a target of the picture's size keeps while its image is larger.
vk::Extent2D WorldExtent(const Scene::Header& header);

/// A target's image, null when the renderer has none for it.
vk::Image TargetImage(u32 target);

/// A target's image view, null when the renderer has none for it.
vk::ImageView TargetView(u32 target);

/// After Record: copies a target's pixels to buffer, rows of 4 bytes per pixel in RGBA order.
void CopyTarget(vk::CommandBuffer cmd, u32 target, vk::Buffer buffer);

/// The index of the screen drawing's first run of the HUD on the back buffer, or the number of runs
/// when it draws none there.
u32 HudRun(const Scene::Header& header, const u8* packet);

/// Outside rendering: draws the runs from first up to end of the packet at offset in buffer, whose
/// device address is address. If hudless is not null, the back buffer's runs that are not the HUD's
/// draw into it too: it has the back buffer's size and format, and rests in ShaderReadOnlyOptimal.
void Record(vk::CommandBuffer cmd, const Scene::Header& header, const u8* packet, u64 address,
            vk::Buffer buffer, u64 offset, u32 first = 0, u32 end = ~0u,
            const Image* hudless = nullptr);

/// The player's contrast and saturation as contrast_saturation.glsl takes them: how far each is
/// from 100%, the game's own picture.
struct ContrastSaturation {
    float contrast = 0.0f;
    float saturation = 0.0f;
};

/// Any thread: the finished picture's contrast and saturation in percent, from the next frame.
void SetContrastSaturation(u32 contrast, u32 saturation);

/// What a draw of the finished picture into the window takes.
ContrastSaturation WindowContrastSaturation();

/// The part of a window of extent that shows the frame's back buffer: its own shape, centred.
/// Empty without a back buffer.
vk::Rect2D PresentArea(const Scene::Header& header, vk::Extent2D extent);

/// Inside the window's rendering: draws the back buffer into PresentArea of a window of extent. If
/// generated is true, it draws frame generation's picture instead.
void RecordPresent(vk::CommandBuffer cmd, const Scene::Header& header, vk::Extent2D extent,
                   bool generated = false);

} // namespace Gr2Port::Ui
