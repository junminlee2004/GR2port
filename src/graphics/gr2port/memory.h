// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <mutex>
#include <source_location>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "graphics/gr2port/device.h"

VK_DEFINE_HANDLE(VmaAllocator)
VK_DEFINE_HANDLE(VmaAllocation)
VK_DEFINE_HANDLE(VmaPool)

namespace Gr2Port {

struct Buffer {
    vk::Buffer buffer;
    VmaAllocation allocation = nullptr;
    /// The CPU's view of a host-visible buffer, else null.
    u8* mapped = nullptr;
    vk::DeviceAddress address = 0;
    u64 size = 0;
};

struct Image {
    vk::Image image;
    vk::ImageView view;
    VmaAllocation allocation = nullptr;
    vk::Format format = vk::Format::eUndefined;
    vk::Extent2D extent;
    /// The bytes of its memory.
    u64 size = 0;
    /// The image whose memory it lies in (Memory::CreateImageIn), which its destroy leaves.
    VmaAllocation lender = nullptr;
};

enum class Placement {
    // Device-local memory the CPU never touches.
    Device,
    // Host-visible, coherent memory the CPU writes in order and the GPU reads.
    Upload,
    // As Upload, in system memory: copies and load-time shaders read it once.
    Staging,
    // Host-cached memory the GPU writes and the CPU reads.
    Readback,
    // As Device, in a block the allocator has outside the one it drains: none when there is no
    // room there.
    Moved,
    // Coherent system memory of its own, outside the staging pool: the CPU writes it in order and
    // the GPU reads it in place.
    Host,
    // As Upload, in memory of its own, which a large buffer that goes whole leaves with no hole.
    OwnUpload,
};

/// The renderer's GPU memory, allocated with its own allocator on its own device.
class Memory {
public:
    explicit Memory(const Device& device) : d{device} {}

    /// The Texture Streaming setting caps the budget at that many MB, as a smaller GPU's;
    /// GR2PORT_VRAM_MB in the environment overrides it. Without either, an integrated GPU's budget
    /// is its share of RAM (Settings::RamShare).
    bool Create();

    /// The memory the GPU draws from: its device-local heaps, or every heap of an integrated GPU,
    /// whose memory is all RAM. The process's use and budget, and the renderer's own use, as of the
    /// last Refresh.
    struct Budget {
        u64 usage;
        u64 budget;
        u64 own;
        /// Of own, the bytes the buffers and images take; the rest is free room in its blocks.
        u64 allocated;
    };
    /// Render thread: caps the budget as the Texture Streaming setting of megabytes does, from
    /// the next Refresh on.
    void CapBudget(u64 megabytes);
    /// Render thread, once per frame: reads the budget again.
    void Refresh(u64 frame);
    Budget DeviceBudget() const {
        return device_budget;
    }
    /// Whether bytes more device-local memory leave the process a headroom under its budget;
    /// if so, they count as used until the next Refresh.
    bool Reserve(u64 bytes);
    /// The device-local memory Reserve leaves free for the driver.
    u64 Headroom() const;

    /// A buffer the GPU reads by device address as well as by binding.
    Buffer CreateBuffer(u64 size, vk::BufferUsageFlags usage, Placement placement,
                        std::source_location where = std::source_location::current());
    void Destroy(Buffer& buffer);

    /// A 2D image with layers layers of levels mip levels, and a view of all of it (an array view
    /// when there are several layers). A mutable-format image names the formats of its views in
    /// view_formats, which lets a driver keep it compressed. A lending image's memory can hold
    /// other images too (CreateImageIn).
    Image CreateImage(vk::Format format, vk::Extent2D extent, vk::ImageUsageFlags usage,
                      vk::ImageAspectFlags aspect, u32 layers = 1, u32 levels = 1,
                      vk::ImageCreateFlags flags = {},
                      std::span<const vk::Format> view_formats = {}, bool lends = false,
                      std::source_location where = std::source_location::current());
    /// A 2D image as CreateImage makes it, in lender's memory beside its phase's images and over
    /// other phases', or in memory of its own when lender has no room. The lender and each phase
    /// are in use at times that never meet; none reads what another left.
    Image CreateImageIn(const Image& lender, u32 phase, vk::Format format, vk::Extent2D extent,
                        vk::ImageUsageFlags usage, vk::ImageAspectFlags aspect, u32 levels = 1,
                        std::source_location where = std::source_location::current());
    /// A 3D image of one mip level, and a 3D view of it.
    Image CreateVolume(vk::Format format, vk::Extent3D extent, vk::ImageUsageFlags usage,
                       std::source_location where = std::source_location::current());
    /// A sampled 2D image with levels mip levels, which copies fill and read, and a view of all
    /// of it with mapping. A cube has six layers and a cube view. A dedicated image has memory
    /// of its own, which its destroy returns to the device. A fixed image, which its owner never
    /// moves, lies in blocks of fixed images, where it keeps no movable image's block from
    /// draining.
    Image CreateTexture(vk::Format format, vk::Extent2D extent, u32 levels,
                        vk::ComponentMapping mapping, bool cube = false, bool dedicated = false,
                        bool moved = false, bool fixed = false);
    void Destroy(Image& image);

    /// A buffer or image in a block that its owner copies elsewhere when the block drains.
    void Movable(VmaAllocation allocation);
    /// Render thread: chooses the block to drain, of those holding only movable allocations, the
    /// one they fill least, at most seven eighths, whose contents fit in its type's other blocks,
    /// where their owners copy them (Placement::Moved). False when none is.
    bool ChooseDrained();
    /// Counts the choices of ChooseDrained.
    u32 Drains() const {
        return drains;
    }
    /// Whether an allocation lies in the block being drained.
    bool Drained(VmaAllocation allocation) const;

    /// After the device is lost, with no buffer or image being made: destroys every buffer and
    /// image made here and not destroyed, with its view, and then the allocator. The driver keeps
    /// what each holds when its device is destroyed with it alive.
    void DestroyAll();

private:
    struct Live {
        vk::Buffer buffer;
        vk::Image image;
        vk::ImageView view;
        bool movable = false;
        /// Whether it lies in the fixed images' pool.
        bool fixed_pool = false;
        /// The block it lies in, none for memory of its own, and its bytes there.
        VkDeviceMemory block = VK_NULL_HANDLE;
        u64 bytes = 0;
    };
    /// A block's bytes in buffers and images, its size, how many of those are not movable, its
    /// memory type, and whether it is the fixed images' pool's, which takes no moved ones.
    struct BlockUse {
        u64 bytes = 0;
        u64 size = 0;
        u32 fixed = 0;
        u32 type = 0;
        bool fixed_pool = false;
    };
    /// Notes a buffer or image made, by its allocation, for DestroyAll and the blocks' use.
    void Track(VmaAllocation allocation, Live made);
    /// Forgets a buffer or image Track noted, before it is destroyed.
    void Forget(VmaAllocation allocation);
    /// The memory types an allocation of bytes may take, or 0 for any: an integrated GPU's
    /// heaps beside its largest are left out while their budgets lack the room.
    u32 TypesWithRoom(u64 bytes);
    /// Creates image_info's image, in memory of its own if dedicated, as Placement::Moved if
    /// moved, or in the fixed images' pool while *fixed, which turns false when the pool does not
    /// take it; false without memory.
    bool AllocateImage(const VkImageCreateInfo& image_info, bool dedicated, Image& image,
                       bool moved = false, bool* fixed = nullptr, bool lends = false);
    /// Logs once what a failed allocation returned, and the heaps and allocations then.
    void LogFailure(VkResult result);
    /// Each heap's size, memory types, use, budget and allocations, for the log.
    std::string HeapList() const;

    const Device& d;
    VmaAllocator allocator = nullptr;
    /// The staging buffers' blocks of host memory, which stay: making one takes the driver up to
    /// 60 ms. None when that memory is the device's.
    VmaPool staging_pool = VK_NULL_HANDLE;
    /// The blocks of the textures that never move, apart from those that do.
    VmaPool fixed_pool = VK_NULL_HANDLE;
    u64 forced_budget = ~u64{0};
    bool integrated = false;
    /// The largest heap, and the memory types of an integrated GPU's other heaps.
    u32 main_heap = 0;
    u32 side_types = 0;
    u32 allocation_limit = 0;
    Budget device_budget{};
    u64 reserved = 0;
    VkDeviceMemory drained = VK_NULL_HANDLE;
    u32 drains = 0;
    /// Blocks drained without getting emptier, which the next choices pass over.
    std::vector<std::pair<VkDeviceMemory, u64>> stuck;
    bool logged_full = false;
    std::atomic<bool> logged_failure = false;
    /// The buffers and images made and not destroyed, and the use of the blocks they lie in.
    std::mutex live_mutex;
    std::unordered_map<VmaAllocation, Live> live;
    /// The phases of CreateImageIn.
    static constexpr u32 LendingPhases = 3;
    /// The bytes CreateImageIn has used of each lending image's memory, by phase.
    std::unordered_map<VmaAllocation, std::array<u64, LendingPhases>> lent;
    /// The images in other images' memory, with their views.
    std::unordered_map<VkImage, vk::ImageView> borrowers;
    std::unordered_map<VkDeviceMemory, BlockUse> blocks;
};

} // namespace Gr2Port
