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

// Frame generation, on the render thread. FSR 3.1's makes from each two of the game's frames the
// frame halfway between them, which the window shows half a frame before the later one; FSR
// 3.1.6's runs where the device takes derivatives in compute shaders, else FSR 3.1.4's. Motion
// Warp moves each of the game's frames on by half its motion, which the window shows half a frame
// after it. Each moves the world's picture without the screen drawing and draws the frame's screen
// drawing over it.
namespace Gr2Port::FrameGeneration {

/// After Upscaler::Start: with frame generation chosen and the GPU able to run it, makes the
/// context for the picture the game will name and render, the scene's size for it, before the game
/// starts, so every pipeline goes into the pipeline cache.
void Start(const Device& device, Memory& memory, vk::Extent2D render, vk::Extent2D picture);

/// Render thread, after the device is lost and the paced presents are done, before Start runs
/// again on a new one: frees the lost device's contexts and images and drops its other objects.
void DeviceGone();

/// Whether the context was made: the velocity pass then writes the motion it reads.
bool Made();

/// With the GPU idle, after Textures::Start and Velocity::Resize: keeps the context for the same
/// sizes, else makes it again for a scene of render and a picture of picture, and names its
/// picture Scene::GeneratedHandle. depth views the scene's depth, character_depth the characters'.
void Resize(vk::Extent2D render, vk::Extent2D picture, vk::ImageView depth,
            vk::ImageView character_depth);

/// Render thread, before the frame's images are acquired: whether the frame takes a generated
/// present before its own, which it does whenever the window's present is SDR.
bool Presents(bool hdr);

/// Outside rendering, before the screen drawing's first run of the HUD on the back buffer, picture
/// of extent, which rests in the shader read layout: copies it as the picture without the HUD.
void CopyHudless(vk::CommandBuffer cmd, vk::Image picture, vk::Extent2D extent);

/// The picture without the HUD that this frame's CopyHudless copied, which the screen drawing's
/// later runs that are not the HUD's draw into too; null when it copied none.
const Image* Hudless();

/// Whether the window shows the generated frame before the frame's own: FSR 3.1's, made between
/// the last frame and this one, and not Motion Warp's, made after this one.
bool GeneratedFirst();

/// Whether Motion Warp makes the generated frames.
bool Warps();

/// The formats of the images of the sprites that move with their emitter: their motion in x and y,
/// and their reversed depth.
inline constexpr vk::Format SpriteMotionFormat = vk::Format::eR16G16Sfloat;
inline constexpr vk::Format SpriteDepthFormat = vk::Format::eR16Sfloat;

/// The images of the sprites that move with their emitter, their motion's and their depth's, and
/// their views.
struct SpriteMotionTarget {
    vk::Image image;
    vk::ImageView view;
    vk::Image depth_image;
    vk::ImageView depth_view;
};

/// Render thread, recording a frame of the world: the images of the sprites that move with their
/// emitter, which the frame's sprites are to be drawn into from undefined, cleared, and left in the
/// general layout for the compute shader to read; none without Motion Warp. Without a call, the
/// frame's warp reads them cleared.
std::optional<SpriteMotionTarget> BeginSpriteMotion();

/// Render thread: whether Motion Warp's frame draws the Character list, which it shows the ground
/// behind (CopyBehind).
bool CopiesBehind();

/// Render thread, recording a frame of the world, outside rendering, just before the Character list
/// draws into the scene and after the sky has, if CopiesBehind: copies scene, the scene's colour
/// image in the colour attachment layout with its view scene_view, at extent in its top left, as
/// the world behind the Character list of the packet at packet_address, whose bytes are at packet,
/// around the blocks where a character may show (Velocity::CharacterBlocksView). Motion Warp's
/// frame shows the ground the Character list uncovers from it. Leaves scene in the colour
/// attachment layout.
void CopyBehind(vk::CommandBuffer cmd, vk::Image scene, vk::ImageView scene_view,
                vk::Extent2D extent, u64 packet_address, const u8* packet);

/// The depth format of the Character list Motion Warp draws into its frame.
inline constexpr vk::Format CharacterDepthFormat = vk::Format::eD32Sfloat;

/// The set the Character list's pipeline for Motion Warp's frame reads the frame's picture without
/// the HUD and the scene's depth through, its set 1; null without Motion Warp.
vk::DescriptorSetLayout CharacterSetLayout();

/// Outside rendering, after the screen drawing and before Record, with a world of the frame's own
/// at picture_extent: begins the rendering the Character list draws into Motion Warp's frame in,
/// at the places its vertices go on to, with set 1 of layout pushed. Returns the share of their
/// motion they go on by; none when Motion Warp makes no frame of this one.
std::optional<float> BeginCharacters(vk::CommandBuffer cmd, vk::PipelineLayout layout,
                                     vk::Extent2D picture_extent);

/// Inside the rendering BeginCharacters began: pushes its set 1 again for another pipeline layout
/// with CharacterSetLayout as set 1.
void PushCharacterSet(vk::CommandBuffer cmd, vk::PipelineLayout layout);

/// Ends the rendering BeginCharacters began.
void EndCharacters(vk::CommandBuffer cmd);

/// Render thread, before the frame's BeginCharacters and Record: how much of the camera's motion
/// since the last frame Motion Warp carries on, 0 to 1. Its frame of the scene, the Character list
/// and the enemies goes on by that much of the share.
void SetCameraSteadiness(float steadiness);
float CameraSteadiness();

/// Render thread, before Record: whether the frame's presents are timed (Swapchain::Timed). Timed,
/// the second shows the whole refreshes nearest half the game's frame time after the first, and
/// Motion Warp's frame goes on by the share of the frame time they are.
void SetTimed(bool timed);

/// Render thread, with the frame's world, before Record: the world draws at extent, in the top left
/// of the scene's images (DynamicResolution).
void SetFrameExtent(vk::Extent2D extent);

/// Outside rendering, after the screen drawing: makes the generated frame from the scene's depth
/// (in the depth read layout) and motion (in the general layout) and from picture, the back
/// buffer, with its view picture_view, at the size Resize took. If world is false, the back buffer
/// holds no world of this frame's: FSR 3.1 moves it by what it sees alone, and Motion Warp makes
/// none. Frames up to completed are done on the GPU. False when the generated frame is not to be
/// shown: the history starts again, or this frame's picture without the HUD was not copied. The
/// generated picture is then sampled through Scene::GeneratedHandle in the shader read layout.
bool Record(vk::CommandBuffer cmd, u64 frame, u64 completed, vk::Image depth, vk::Image motion,
            vk::Image picture, vk::ImageView picture_view, vk::Extent2D picture_extent, bool world);

/// Render thread, or the thread of the paced presents, between a frame's two presents: waits until
/// half the game's frame time has passed since presented, the generated frame's present.
void WaitHalfFrame(std::chrono::steady_clock::time_point presented);

/// Render thread, after the submit of a frame whose presents swapchain paces (Swapchain::Paced):
/// hands them to the thread of the paced presents, which waits for the frame's fence done,
/// presents image generated and image index half a frame apart, in the order GeneratedFirst gives,
/// the first with present id low_latency where reflex is true, between the low latency calls
/// around it, while the render thread goes on to the next frame.
void HandPresents(Swapchain& swapchain, vk::Fence done, u32 generated, u32 index, u64 low_latency,
                  bool reflex);

/// Render thread: waits until the thread of the paced presents has waited for the fences of all
/// frames handed to it but the last kept, or with kept 0 until it has presented them all, as it
/// must before a fence is reset, the device waits idle or the swapchain is made again. False when
/// a present since the last call found that the swapchain needs creating.
bool WaitPresents(u32 kept);

} // namespace Gr2Port::FrameGeneration
