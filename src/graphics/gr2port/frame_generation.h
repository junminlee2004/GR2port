// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <optional>

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/memory.h"

namespace Gr2Port {
class Memory;
class Swapchain;
} // namespace Gr2Port

// Frame generation, on the render thread. FSR 3.1 makes the frame halfway between each two of the
// game's, shown half a frame before the later one. Motion Warp moves each of the game's frames on
// by half its motion, shown half a frame after it. Both draw the frame's screen drawing over it.
namespace Gr2Port::FrameGeneration {

/// After Upscaler::Start: with frame generation chosen and the GPU able to run it, makes the
/// context for the picture the game will name and the scene's size render, so that its pipelines go
/// into the pipeline cache before the game starts.
void Start(const Device& device, Memory& memory, vk::Extent2D render, vk::Extent2D picture);

/// Render thread, after the device is lost and the paced presents are done: frees the lost device's
/// contexts and images and drops its other objects. Start then runs again.
void DeviceGone();

/// Whether the context was made: the velocity pass then writes the motion it reads.
bool Made();

/// With the GPU idle, after Textures::Start and Velocity::Resize: makes the context again if a size
/// changed, and names its picture Scene::GeneratedHandle. depth and character_depth view the
/// scene's and the characters' depth.
void Resize(vk::Extent2D render, vk::Extent2D picture, vk::ImageView depth,
            vk::ImageView character_depth);

/// Render thread, before the frame's images are acquired: whether the frame takes a generated
/// present too, which it does whenever the window's present is SDR.
bool Presents(bool hdr);

/// Outside rendering, before the HUD's first run: copies the back buffer, picture of extent in the
/// shader read layout, as the picture without the HUD.
void CopyHudless(vk::CommandBuffer cmd, vk::Image picture, vk::Extent2D extent);

/// Outside rendering, in place of CopyHudless, which it spares: the image as an attachment for the
/// rendering that draws the picture without the HUD; null when the frame takes none.
vk::ImageView BeginHudless(vk::CommandBuffer cmd, vk::Extent2D extent);

/// After that rendering: leaves the image for shaders to read.
void EndHudless(vk::CommandBuffer cmd);

/// This frame's picture without the HUD, which later screen drawing other than the HUD's draws into
/// too; null when there is none.
const Image* Hudless();

/// Whether the window shows the generated frame before the frame's own: FSR 3.1's, not Motion
/// Warp's.
bool GeneratedFirst();

/// Whether Motion Warp makes the generated frames.
bool Warps();

/// The format of the image of the sprites that move with their emitter: their motion in x and y,
/// and their reversed depth in z.
inline constexpr vk::Format SpriteMotionFormat = vk::Format::eR16G16B16A16Sfloat;

/// The image of the sprites that move with their emitter and its view, and the frame's size in it:
/// a texel for each of Motion Warp's nearest surfaces, in its top left.
struct SpriteMotionTarget {
    vk::Image image;
    vk::ImageView view;
    vk::Extent2D extent;
};

/// Render thread, recording a frame of the world: the image for the frame's sprites that move with
/// their emitter, to be drawn into from undefined, cleared, and left in the general layout; none
/// without Motion Warp. Without a call, the frame's warp reads none of it.
std::optional<SpriteMotionTarget> BeginSpriteMotion();

/// Render thread: whether the frame copies the world behind the Character list (CopyBehind).
bool CopiesBehind();

/// The game's motion blur of a frame: none, its two reconstructions, or motion blur Low's one.
enum class Blur : u32 {
    None,
    Game,
    Low,
};

/// Render thread, outside rendering, if CopiesBehind: after the sky and before the Character list
/// draws, copies scene under the frame's fog, as what Motion Warp shows where the list uncovers the
/// ground, and marks where the list shows. scene rests in the colour attachment layout, the depths
/// and the characters' motion are readable, and EndBehind follows.
void CopyBehind(vk::CommandBuffer cmd, vk::Image scene, vk::ImageView scene_view,
                vk::ImageView depth_view, vk::Extent2D extent, u64 packet_address, const u8* packet,
                Blur blur);

/// Render thread, between CopyBehind and EndBehind: the copy, in the scene's format and the colour
/// attachment layout, for the draws over the frame's fog. They keep its alpha, the distance.
vk::ImageView BehindView();

/// Outside rendering, after the draws over CopyBehind's copy: leaves the copy for the warp to read.
void EndBehind(vk::CommandBuffer cmd);

/// Render thread, after CopyBehind: the image, in the general layout, in which the outlines mark
/// their lines for Motion Warp (Contours::Record); none without a copy or without fragment_stores.
vk::ImageView CarriedView();

/// The depth format of the Character list Motion Warp draws into its frame.
inline constexpr vk::Format CharacterDepthFormat = vk::Format::eD32Sfloat;

/// Set 1 of the Character list's pipeline for Motion Warp's frame: the picture without the HUD and
/// the scene's depth; null without Motion Warp.
vk::DescriptorSetLayout CharacterSetLayout();

/// Outside rendering, between the screen drawing and Record, in a frame with a world: begins the
/// rendering the Character list draws into Motion Warp's frame in, with set 1 of layout pushed.
/// Returns the share of their motion its vertices go on by; none when the frame is not warped.
std::optional<float> BeginCharacters(vk::CommandBuffer cmd, vk::PipelineLayout layout,
                                     vk::Extent2D picture_extent);

/// Inside BeginCharacters' rendering: pushes its set 1 again for another pipeline layout.
void PushCharacterSet(vk::CommandBuffer cmd, vk::PipelineLayout layout);

/// Ends the rendering BeginCharacters began.
void EndCharacters(vk::CommandBuffer cmd);

/// Render thread, before BeginCharacters and Record: how much of the camera's motion since the last
/// frame Motion Warp carries on, 0 to 1, which scales its share.
void SetCameraSteadiness(float steadiness);
float CameraSteadiness();

/// Render thread, before Record: whether the presents are timed (Swapchain::Timed). The second then
/// shows the whole refreshes nearest half the frame time after the first, and Motion Warp's frame
/// goes on by the share of the frame time they are.
void SetTimed(bool timed);

/// Render thread, with the frame's world, before Record: the world draws at extent, in the top left
/// of the scene's images (DynamicResolution), from the packet at packet_address.
void SetFrame(vk::Extent2D extent, u64 packet_address);

/// Outside rendering, after the screen drawing: makes the generated frame, which is sampled through
/// Scene::GeneratedHandle, from depth (depth read layout), motion (general layout) and the back
/// buffer picture; false when it is not to be shown. If world is false, FSR 3.1 moves the picture
/// by what it sees alone and Motion Warp makes none. Frames up to completed are done on the GPU. If
/// shown, the picture's size in the window, is its own, Motion Warp leaves its last pass to the
/// window's pass (DrawsWindow).
bool Record(vk::CommandBuffer cmd, u64 frame, u64 completed, vk::Image depth, vk::Image motion,
            vk::Image picture, vk::ImageView picture_view, vk::Extent2D picture_extent, bool world,
            vk::Extent2D shown);

/// With the GPU idle: the window's images, for Motion Warp's pass into the window.
void SetWindow(vk::Format format, vk::Extent2D extent, Turn turn);

/// After Record: whether it left Motion Warp's last pass to the generated frame's window pass
/// (DrawWindow), which draws it in place of the generated picture where Record returned true.
bool DrawsWindow();

/// The format of the depth that BeginWindow gives the window's rendering.
inline constexpr vk::Format WindowDepthFormat = vk::Format::eD16Unorm;

/// Outside rendering, if DrawsWindow: the depth attachment of the rendering DrawWindow draws in.
vk::RenderingAttachmentInfo BeginWindow(vk::CommandBuffer cmd);

/// Inside the window's rendering, with DrawsWindow: draws Motion Warp's frame into area, the part
/// of the window's image that shows the picture.
void DrawWindow(vk::CommandBuffer cmd, vk::Rect2D area);

/// Outside rendering, after the generated frame's window pass: lets go of what Record left for it.
void EndWindow(vk::CommandBuffer cmd);

/// Render thread, or the thread of the paced presents, between a frame's two presents: waits until
/// half the game's frame time has passed since presented, the generated frame's present.
void WaitHalfFrame(std::chrono::steady_clock::time_point presented);

/// Render thread, after the submit of a frame whose presents swapchain paces (Swapchain::Paced):
/// the thread of the paced presents waits for the fence done and presents images generated and
/// index half a frame apart, in GeneratedFirst's order, the first with present id low_latency if
/// reflex is true.
void HandPresents(Swapchain& swapchain, vk::Fence done, u32 generated, u32 index, u64 low_latency,
                  bool reflex);

/// Render thread: waits until that thread has waited for the fences of all frames but the last
/// kept, or with kept 0 has presented them all, as it must before a fence is reset, the device
/// waits idle or the swapchain is made again. False when a present since the last call needs a new
/// swapchain.
bool WaitPresents(u32 kept);

} // namespace Gr2Port::FrameGeneration
