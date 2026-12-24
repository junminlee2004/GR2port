// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <span>

#include "common/arch.h"
#include "common/types.h"
#include "graphics/gr2port/window_turn.h"
#include "graphics/renderer_vulkan/vk_common.h"

struct SDL_Window;

namespace Gr2Port {

#if defined(__linux__) && defined(ARCH_ARM64)
/// Puts the options of Mesa's drivers for ARM GPUs (Turnip, PanVK, RADV for Samsung Xclipse) in
/// the environment, where the drivers read them; an option the player set stays as it is.
void SetMesaOptions();
#endif

/// The renderer's Vulkan instance and device. Every call goes through dispatch.
struct Device {
    vk::detail::DispatchLoaderDynamic dispatch;
    vk::Instance instance;
    vk::SurfaceKHR surface;
    /// Android: the native window the surface was made for.
    void* surface_window = nullptr;
    vk::PhysicalDevice gpu;
    vk::Device device;
    vk::Queue queue;
    /// A second queue of the same family for the catcher's probe, or none.
    vk::Queue probe_queue;
    u32 queue_family = 0;
    /// With frame generation, a queue of present_family for its presents without VSync, or none.
    vk::Queue present_queue;
    u32 present_family = 0;
    vk::DriverId driver_id{};
    /// The model of an Adreno, as 650; 0 for another GPU.
    u32 adreno_model = 0;
    /// Nanoseconds per timestamp tick, or 0 when the queue has no timestamps.
    double timestamp_period = 0.0;
    /// The device reports the process's memory use and budget (VK_EXT_memory_budget).
    bool memory_budget = false;
    bool geometry_shaders = false;
    bool tessellation_shaders = false;
    /// Storage images may have formats such as R8 (shaderStorageImageExtendedFormats).
    bool storage_extended_formats = false;
    /// Vertex shaders may write storage buffers (vertexPipelineStoresAndAtomics).
    bool vertex_stores = false;
    /// Pixel shaders may write storage images (fragmentStoresAndAtomics).
    bool fragment_stores = false;
    /// Shaders may read and write 8-bit and 16-bit values of storage buffers
    /// (storageBuffer8BitAccess, storageBuffer16BitAccess).
    bool storage_8bit = false;
    bool storage_16bit = false;
    /// Pipelines may name their subgroups' size (subgroupSizeControl); only asked of an Adreno 6xx.
    bool subgroup_size_control = false;
    /// A lost device reports the last checkpoints (VK_NV_device_diagnostic_checkpoints).
    bool checkpoints = false;
    /// A lost device reports the fault (VK_EXT_device_fault).
    bool device_fault = false;
    /// The fault comes with the driver's own record of it (deviceFaultVendorBinary).
    bool fault_binary = false;
    /// The driver tracks resources and marks its own checkpoints for that record
    /// (VK_NV_device_diagnostics_config).
    bool driver_diagnostics = false;
    /// With the catcher on, the GPU writes numbers between commands (VK_AMD_buffer_marker).
    bool buffer_marker = false;
    /// A colour attachment's blend enable and equation can be dynamic state
    /// (VK_EXT_extended_dynamic_state3).
    bool dynamic_blend = false;
    /// Swapchains take the HDR metadata of their content (VK_EXT_hdr_metadata).
    bool hdr_metadata = false;
    /// NVIDIA Reflex's sleep and markers (VK_NV_low_latency2), with the ids of presents that its
    /// markers name (VK_KHR_present_id) and the timeline semaphore its sleep signals.
    bool low_latency2 = false;
    /// AMD Anti-Lag 2 (VK_AMD_anti_lag), from the driver or from Mesa's layer.
    bool anti_lag = false;
    /// On Android: presents carry the time they are to show at, and the times they showed come
    /// back (VK_GOOGLE_display_timing), which frame generation's paced presents take.
    bool display_timing = false;
    /// Shaders read a clock that runs the same on the whole GPU (VK_KHR_shader_clock's
    /// shaderDeviceClock): the shadow pass's time budget.
    bool device_clock = false;
    /// Every pipeline is made through this cache, which a file keeps between runs.
    vk::PipelineCache pipeline_cache;
};

/// Records a barrier on the first mip level and layer of image's aspect.
void ImageBarrier(const Device& device, vk::CommandBuffer cmd, vk::Image image,
                  vk::ImageLayout from, vk::ImageLayout to, vk::PipelineStageFlags2 src_stage,
                  vk::AccessFlags2 src_access, vk::PipelineStageFlags2 dst_stage,
                  vk::AccessFlags2 dst_access,
                  vk::ImageAspectFlags aspect = vk::ImageAspectFlagBits::eColor);

/// Records a barrier on all memory: the src stages' accesses finish before the dst stages'.
void GlobalBarrier(const Device& device, vk::CommandBuffer cmd, vk::PipelineStageFlags2 src_stage,
                   vk::AccessFlags2 src_access, vk::PipelineStageFlags2 dst_stage,
                   vk::AccessFlags2 dst_access);

/// Records image barriers together.
void ImageBarriers(const Device& device, vk::CommandBuffer cmd,
                   std::span<const vk::ImageMemoryBarrier2> barriers);

/// Sets the viewport and the scissor to the whole extent.
void SetViewportAndScissor(const Device& device, vk::CommandBuffer cmd, vk::Extent2D extent);

/// Creates the instance, window's surface, and a device on the first discrete GPU, else the first
/// GPU, with the features the renderer needs and a queue family that draws and presents to it.
bool CreateDevice(SDL_Window* window, Device& device);

/// After the device is lost, with no object being made and Memory's destroyed: destroys the objects
/// left, whose memory the driver would keep, then the device, and makes a new one on the same GPU.
/// If the driver makes none, makes the instance, the surface and the device again. False when none
/// is made.
bool RemakeDevice(SDL_Window* window, Device& device);

#ifdef __ANDROID__
/// Whether window has another native window than the surface's: Android takes it away in the
/// background and makes a new one on return, and presents to the old one never show.
bool SurfaceReplaced(SDL_Window* window, const Device& device);

/// Whether the surface's size or turn differs from extent and turn, the swapchain's. The surface
/// tells a new size only after a present, so a swapchain made while the window turns may have the
/// old size, and Android scales its images to the surface.
bool SurfaceResized(const Device& device, vk::Extent2D extent, Turn turn);

/// With the GPU idle and no swapchain on the surface: makes the surface again, for window's
/// native window now. False when it could not.
bool RemakeSurface(SDL_Window* window, Device& device);
#endif

} // namespace Gr2Port
