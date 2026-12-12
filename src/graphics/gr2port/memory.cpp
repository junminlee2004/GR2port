// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#else
#include <unistd.h>
#endif

#include <fmt/format.h>

#include "common/logging/log.h"
#include "graphics/gr2port/device_lost.h"
#include "graphics/gr2port/memory.h"
#include "graphics/gr2port/settings.h"

// After vk_common.h, which sets the Vulkan header options.
#include <vk_mem_alloc.h>
#include <vulkan/vulkan_format_traits.hpp>

namespace Gr2Port {

namespace {

// Device-local memory the renderer leaves free for the driver.
constexpr u64 HeadroomBytes = 64_MB;
// A device-local heap at most this size beside the main one is the host-visible BAR window.
constexpr u64 MaxBarHeap = 512_MB;
// Small blocks keep the memory the allocator holds close to what the renderer uses.
constexpr u64 BlockSize = 32_MB;
// The staging pool's blocks that stay, enough for the uploads in flight and the copies beside them.
constexpr size_t StagingBlocks = 4;
// The fixed textures take a few MB: smaller blocks leave less of them empty.
constexpr u64 FixedBlockSize = 8_MB;
// Device-local allocations at least this large are logged with the code that made them.
constexpr u64 LoggedBytes = 8_MB;
// The allocator makes a block in a heap while the heap's budget has room for it, and a block is
// at least this large and at least the allocation. Without the room every buffer and image gets
// device memory of its own, and a driver takes only a few thousand of those.
constexpr u64 LeastBlockRoom = 16_MB;

void LogLarge(const std::source_location& where, u64 bytes, std::string_view what) {
    if (bytes < LoggedBytes) {
        return;
    }
    LOG_INFO(Render_Vulkan, "GR2port memory: {:.1f} MB for {} at {}:{}",
             static_cast<double>(bytes) / (1 << 20), what,
             std::filesystem::path{where.file_name()}.filename().string(), where.line());
}

// The machine's RAM: on Windows the installed modules', which include what firmware keeps for an
// integrated GPU; elsewhere what the system manages. 0 when the system does not tell.
u64 InstalledRam() {
#ifdef _WIN32
    ULONGLONG kilobytes = 0;
    if (GetPhysicallyInstalledSystemMemory(&kilobytes)) {
        return u64{kilobytes} << 10;
    }
    MEMORYSTATUSEX status{.dwLength = sizeof(MEMORYSTATUSEX)};
    return GlobalMemoryStatusEx(&status) ? status.ullTotalPhys : 0;
#elif defined(__APPLE__)
    u64 bytes = 0;
    size_t size = sizeof(bytes);
    return sysctlbyname("hw.memsize", &bytes, &size, nullptr, 0) == 0 ? bytes : 0;
#else
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long page_size = sysconf(_SC_PAGE_SIZE);
    return pages > 0 && page_size > 0 ? static_cast<u64>(pages) * static_cast<u64>(page_size) : 0;
#endif
}

// The bytes of an image's texels, a third more with mip levels.
u64 ImageBytes(const VkImageCreateInfo& info) {
    const vk::Format format = static_cast<vk::Format>(info.format);
    const std::array<u8, 3> block = vk::blockExtent(format);
    const u64 columns = (info.extent.width + block[0] - 1) / block[0];
    const u64 rows = (info.extent.height + block[1] - 1) / block[1];
    const u64 bytes = columns * rows * info.extent.depth * info.arrayLayers * vk::blockSize(format);
    return info.mipLevels > 1 ? bytes * 4 / 3 : bytes;
}

// A pool of host memory for the staging buffers that keeps StagingBlocks blocks: the driver takes
// up to 60 ms to make one. None when that memory is the device's.
VmaPool CreateStagingPool(VmaAllocator allocator) {
    const VkBufferCreateInfo buffer{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = 1_MB,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
    };
    const VmaAllocationCreateInfo allocation{
        .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                 VMA_ALLOCATION_CREATE_MAPPED_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
        .requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
    };
    u32 type = 0;
    const VkPhysicalDeviceMemoryProperties* properties = nullptr;
    vmaGetMemoryProperties(allocator, &properties);
    if (vmaFindMemoryTypeIndexForBufferInfo(allocator, &buffer, &allocation, &type) != VK_SUCCESS ||
        (properties->memoryHeaps[properties->memoryTypes[type].heapIndex].flags &
         VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
        return VK_NULL_HANDLE;
    }
    const VmaPoolCreateInfo info{
        .memoryTypeIndex = type,
        .blockSize = BlockSize,
        .minBlockCount = StagingBlocks,
    };
    VmaPool pool = VK_NULL_HANDLE;
    return vmaCreatePool(allocator, &info, &pool) == VK_SUCCESS ? pool : VK_NULL_HANDLE;
}

// A pool of device memory for the textures that never move. Among the movable ones, each would
// keep its block from draining.
VmaPool CreateFixedPool(VmaAllocator allocator) {
    const VkImageCreateInfo image{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = {64, 64, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
    };
    const VmaAllocationCreateInfo allocation{.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    u32 type = 0;
    if (vmaFindMemoryTypeIndexForImageInfo(allocator, &image, &allocation, &type) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    const VmaPoolCreateInfo info{
        .memoryTypeIndex = type,
        .blockSize = FixedBlockSize,
    };
    VmaPool pool = VK_NULL_HANDLE;
    return vmaCreatePool(allocator, &info, &pool) == VK_SUCCESS ? pool : VK_NULL_HANDLE;
}

} // namespace

bool Memory::Create() {
    const VmaVulkanFunctions functions{
        .vkGetInstanceProcAddr = d.dispatch.vkGetInstanceProcAddr,
        .vkGetDeviceProcAddr = d.dispatch.vkGetDeviceProcAddr,
    };
    const VmaAllocatorCreateInfo info{
        .flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT |
                 (d.memory_budget ? VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT : 0u),
        .physicalDevice = d.gpu,
        .device = d.device,
        .preferredLargeHeapBlockSize = BlockSize,
        .pVulkanFunctions = &functions,
        .instance = d.instance,
        .vulkanApiVersion = VK_API_VERSION_1_3,
    };
    if (vmaCreateAllocator(&info, &allocator) != VK_SUCCESS) {
        LOG_ERROR(Render_Vulkan, "GR2port: no memory allocator");
        return false;
    }
    staging_pool = CreateStagingPool(allocator);
    const vk::PhysicalDeviceProperties gpu = d.gpu.getProperties(d.dispatch);
    integrated = gpu.deviceType == vk::PhysicalDeviceType::eIntegratedGpu;
    // An integrated GPU's allocations choose a heap with room each time.
    if (!integrated) {
        fixed_pool = CreateFixedPool(allocator);
    }
    allocation_limit = gpu.limits.maxMemoryAllocationCount;
    const VkPhysicalDeviceMemoryProperties* properties = nullptr;
    vmaGetMemoryProperties(allocator, &properties);
    for (u32 i = 0; i < properties->memoryHeapCount; i++) {
        if (properties->memoryHeaps[i].size > properties->memoryHeaps[main_heap].size) {
            main_heap = i;
        }
    }
    for (u32 i = 0; integrated && i < properties->memoryTypeCount; i++) {
        if (properties->memoryTypes[i].heapIndex != main_heap) {
            side_types |= 1u << i;
        }
    }
    CapBudget(Settings::Get().graphics.texture_streaming_mb);
    return true;
}

void Memory::CapBudget(u64 megabytes) {
    // GR2PORT_VRAM_MB in the environment, which tests set, replaces the setting.
    if (const char* forced = std::getenv("GR2PORT_VRAM_MB"); forced != nullptr) {
        megabytes = std::strtoull(forced, nullptr, 10);
    }
    u64 budget = ~u64{0};
    if (megabytes != 0) {
        budget = megabytes << 20;
    } else if (integrated) {
        budget = Settings::RamShare(InstalledRam());
    }
    if (budget == forced_budget) {
        return;
    }
    forced_budget = budget;
    if (megabytes != 0) {
        LOG_INFO(Render_Vulkan, "GR2port memory: device-local budget capped at {} MB", megabytes);
    } else if (integrated) {
        LOG_INFO(Render_Vulkan,
                 "GR2port memory: an integrated GPU draws from every heap, at most {} MB of the "
                 "{} MB of RAM",
                 forced_budget >> 20, InstalledRam() >> 20);
    } else {
        LOG_INFO(Render_Vulkan, "GR2port memory: device-local budget as the driver gives it");
    }
}

Buffer Memory::CreateBuffer(u64 size, vk::BufferUsageFlags usage, Placement placement,
                            std::source_location where) {
    const VkBufferCreateInfo buffer_info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage =
            static_cast<VkBufferUsageFlags>(usage | vk::BufferUsageFlagBits::eShaderDeviceAddress),
    };
    VmaAllocationCreateInfo allocation_info{.usage = VMA_MEMORY_USAGE_AUTO};
    if (placement == Placement::Moved) {
        allocation_info.flags = VMA_ALLOCATION_CREATE_NEVER_ALLOCATE_BIT;
    } else if (placement == Placement::Staging) {
        allocation_info.pool = staging_pool;
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
        allocation_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                                VMA_ALLOCATION_CREATE_MAPPED_BIT;
        allocation_info.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    } else if (placement == Placement::Upload || placement == Placement::OwnUpload) {
        allocation_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                                VMA_ALLOCATION_CREATE_MAPPED_BIT;
        if (placement == Placement::OwnUpload) {
            allocation_info.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
        }
        allocation_info.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    } else if (placement == Placement::Host) {
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
        allocation_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                                VMA_ALLOCATION_CREATE_MAPPED_BIT |
                                VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
        allocation_info.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    } else if (placement == Placement::Readback) {
        allocation_info.flags =
            VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        // PanVK on a Mali's kbase driver has no memory both cached and coherent: the reads then
        // come uncached.
        allocation_info.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        allocation_info.preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    }
    allocation_info.memoryTypeBits = TypesWithRoom(size);
    Buffer buffer{.size = size};
    VkBuffer handle = VK_NULL_HANDLE;
    VmaAllocationInfo result{};
    VkResult made = vmaCreateBuffer(allocator, &buffer_info, &allocation_info, &handle,
                                    &buffer.allocation, &result);
    if (placement == Placement::Moved && made == VK_SUCCESS && Drained(buffer.allocation)) {
        vmaDestroyBuffer(allocator, handle, buffer.allocation);
        made = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    if (placement == Placement::Moved && made != VK_SUCCESS) {
        return {};
    }
    if (made != VK_SUCCESS && allocation_info.pool != VK_NULL_HANDLE) {
        // A buffer the pool's memory type does not take.
        allocation_info.pool = VK_NULL_HANDLE;
        made = vmaCreateBuffer(allocator, &buffer_info, &allocation_info, &handle,
                               &buffer.allocation, &result);
    }
    if (made != VK_SUCCESS && allocation_info.memoryTypeBits != 0) {
        // No memory type of a heap with room takes this buffer.
        allocation_info.memoryTypeBits = 0;
        made = vmaCreateBuffer(allocator, &buffer_info, &allocation_info, &handle,
                               &buffer.allocation, &result);
    }
    if (made != VK_SUCCESS) {
        LogFailure(made);
        LOG_ERROR(Render_Vulkan, "GR2port: no memory for a buffer of {} bytes", size);
        return {};
    }
    buffer.buffer = handle;
    if (placement == Placement::Device) {
        LogLarge(where, result.size, "a buffer");
    }
    buffer.mapped = static_cast<u8*>(result.pMappedData);
    buffer.address = d.device.getBufferAddress({.buffer = buffer.buffer}, d.dispatch);
    DeviceLost::AddBuffer(buffer.address, size, where, buffer.mapped,
                          reinterpret_cast<u64>(static_cast<VkBuffer>(buffer.buffer)));
    Track(buffer.allocation, {.buffer = buffer.buffer});
    return buffer;
}

std::string Memory::HeapList() const {
    const VkPhysicalDeviceMemoryProperties* properties = nullptr;
    vmaGetMemoryProperties(allocator, &properties);
    std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets{};
    vmaGetHeapBudgets(allocator, budgets.data());
    std::string list;
    for (u32 i = 0; i < properties->memoryHeapCount; i++) {
        const VkMemoryHeap& heap = properties->memoryHeaps[i];
        std::string types;
        for (u32 type = 0; type < properties->memoryTypeCount; type++) {
            if (properties->memoryTypes[type].heapIndex == i) {
                types +=
                    fmt::format(" {}:{:#x}", type, properties->memoryTypes[type].propertyFlags);
            }
        }
        list += fmt::format(
            "{}heap {} of {} MB ({}memory types and flags{}): {} of a {} MB budget in use, {} "
            "allocations",
            i == 0 ? "" : "; ", i, heap.size >> 20,
            (heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 ? "device-local, " : "", types,
            budgets[i].usage >> 20, budgets[i].budget >> 20, budgets[i].statistics.blockCount);
    }
    return list;
}

u32 Memory::TypesWithRoom(u64 bytes) {
    if (side_types == 0) {
        return 0;
    }
    const VkPhysicalDeviceMemoryProperties* properties = nullptr;
    vmaGetMemoryProperties(allocator, &properties);
    std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets{};
    vmaGetHeapBudgets(allocator, budgets.data());
    u32 full = 0;
    for (u32 i = 0; i < properties->memoryTypeCount; i++) {
        const VmaBudget& heap = budgets[properties->memoryTypes[i].heapIndex];
        if ((side_types >> i & 1) != 0 &&
            heap.usage + std::max(bytes * 2, LeastBlockRoom) > heap.budget) {
            full |= 1u << i;
        }
    }
    return full == 0 ? 0 : ~full;
}

void Memory::LogFailure(VkResult result) {
    if (logged_failure.exchange(true)) {
        return;
    }
    LOG_ERROR(Render_Vulkan,
              "GR2port memory: an allocation failed with {}; {}; the driver takes {} allocations",
              vk::to_string(static_cast<vk::Result>(result)), HeapList(), allocation_limit);
}

void Memory::Refresh(u64 frame) {
    vmaSetCurrentFrameIndex(allocator, static_cast<u32>(frame));
    const VkPhysicalDeviceMemoryProperties* properties = nullptr;
    vmaGetMemoryProperties(allocator, &properties);
    std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets{};
    vmaGetHeapBudgets(allocator, budgets.data());
    device_budget = {};
    const VmaBudget& main = budgets[main_heap];
    for (u32 i = 0; i < properties->memoryHeapCount; i++) {
        const VkMemoryHeap& heap = properties->memoryHeaps[i];
        if (!integrated && (heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0) {
            continue;
        }
        // NVIDIA's driver counts the BAR heap's allocations in the main heap's usage as well:
        // when the main heap's usage covers this allocator's blocks in both, the BAR heap is
        // left out so it counts once.
        if (!integrated && i != main_heap && heap.size <= MaxBarHeap &&
            main.usage >= main.statistics.blockBytes + budgets[i].statistics.blockBytes) {
            device_budget.own += budgets[i].statistics.blockBytes;
            device_budget.allocated += budgets[i].statistics.allocationBytes;
            continue;
        }
        device_budget.usage += budgets[i].usage;
        device_budget.budget += budgets[i].budget;
        device_budget.own += budgets[i].statistics.blockBytes;
        device_budget.allocated += budgets[i].statistics.allocationBytes;
    }
    device_budget.budget = std::min(device_budget.budget, forced_budget);
    reserved = 0;
}

u64 Memory::Headroom() const {
    return HeadroomBytes;
}

bool Memory::Reserve(u64 bytes) {
    if (device_budget.usage + reserved + bytes + Headroom() > device_budget.budget) {
        if (!logged_full) {
            logged_full = true;
            LOG_WARNING(Render_Vulkan,
                        "GR2port: device memory is {} of {} MB; uploads wait for room",
                        device_budget.usage >> 20, device_budget.budget >> 20);
        }
        return false;
    }
    reserved += bytes;
    return true;
}

void Memory::Destroy(Buffer& buffer) {
    if (buffer.allocation != nullptr) {
        DeviceLost::RemoveBuffer(buffer.address);
        Forget(buffer.allocation);
        vmaDestroyBuffer(allocator, buffer.buffer, buffer.allocation);
    }
    buffer = {};
}

Image Memory::CreateImage(vk::Format format, vk::Extent2D extent, vk::ImageUsageFlags usage,
                          vk::ImageAspectFlags aspect, u32 layers, u32 levels,
                          vk::ImageCreateFlags flags, std::span<const vk::Format> view_formats,
                          bool lends, std::source_location where) {
    const VkImageFormatListCreateInfo format_list{
        .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO,
        .viewFormatCount = static_cast<u32>(view_formats.size()),
        .pViewFormats = reinterpret_cast<const VkFormat*>(view_formats.data()),
    };
    const VkImageCreateInfo image_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = view_formats.empty() ? nullptr : &format_list,
        .flags = static_cast<VkImageCreateFlags>(flags),
        .imageType = VK_IMAGE_TYPE_2D,
        .format = static_cast<VkFormat>(format),
        .extent = {extent.width, extent.height, 1},
        .mipLevels = levels,
        .arrayLayers = layers,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = static_cast<VkImageUsageFlags>(usage),
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    Image image{.format = format, .extent = extent};
    if (!AllocateImage(image_info, true, image, false, nullptr, lends)) {
        LOG_ERROR(Render_Vulkan, "GR2port: no memory for a {}x{} {} image", extent.width,
                  extent.height, vk::to_string(format));
        return {};
    }
    LogLarge(where, image.size,
             fmt::format("a {}x{} {} image", extent.width, extent.height, vk::to_string(format)));
    const vk::ImageViewCreateInfo view_info{
        .image = image.image,
        .viewType = layers > 1 ? vk::ImageViewType::e2DArray : vk::ImageViewType::e2D,
        .format = format,
        .subresourceRange = {aspect, 0, levels, 0, layers},
    };
    image.view = d.device.createImageView(view_info, nullptr, d.dispatch).value;
    Track(image.allocation, {.image = image.image, .view = image.view});
    return image;
}

Image Memory::CreateImageIn(const Image& lender, u32 phase, vk::Format format, vk::Extent2D extent,
                            vk::ImageUsageFlags usage, vk::ImageAspectFlags aspect, u32 levels,
                            std::source_location where) {
    const vk::ImageCreateInfo image_info{
        .imageType = vk::ImageType::e2D,
        .format = format,
        .extent = {extent.width, extent.height, 1},
        .mipLevels = levels,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = usage,
        .initialLayout = vk::ImageLayout::eUndefined,
    };
    const bool borrows = lender.allocation != nullptr && phase < LendingPhases;
    const vk::ResultValue<vk::Image> made =
        borrows ? d.device.createImage(image_info, nullptr, d.dispatch)
                : vk::ResultValue<vk::Image>{vk::Result::eErrorUnknown, {}};
    if (made.result == vk::Result::eSuccess) {
        const vk::Image handle = made.value;
        const vk::MemoryRequirements needs =
            d.device.getImageMemoryRequirements(handle, d.dispatch);
        VmaAllocationInfo info{};
        vmaGetAllocationInfo(allocator, lender.allocation, &info);
        std::scoped_lock lock{live_mutex};
        u64& used = lent[lender.allocation][phase];
        const u64 offset = (used + needs.alignment - 1) / needs.alignment * needs.alignment;
        if ((needs.memoryTypeBits & (1u << info.memoryType)) != 0 &&
            offset + needs.size <= info.size &&
            vmaBindImageMemory2(allocator, lender.allocation, offset, static_cast<VkImage>(handle),
                                nullptr) == VK_SUCCESS) {
            const vk::ImageViewCreateInfo view_info{
                .image = handle,
                .viewType = vk::ImageViewType::e2D,
                .format = format,
                .subresourceRange = {aspect, 0, levels, 0, 1},
            };
            const vk::ImageView view =
                d.device.createImageView(view_info, nullptr, d.dispatch).value;
            used = offset + needs.size;
            borrowers.emplace(static_cast<VkImage>(handle), view);
            return {.image = handle,
                    .view = view,
                    .format = format,
                    .extent = extent,
                    .size = needs.size,
                    .lender = lender.allocation};
        }
        d.device.destroyImage(handle, nullptr, d.dispatch);
    }
    return CreateImage(format, extent, usage, aspect, 1, levels, {}, {}, false, where);
}

Image Memory::CreateVolume(vk::Format format, vk::Extent3D extent, vk::ImageUsageFlags usage,
                           std::source_location where) {
    const VkImageCreateInfo image_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_3D,
        .format = static_cast<VkFormat>(format),
        .extent = {extent.width, extent.height, extent.depth},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = static_cast<VkImageUsageFlags>(usage),
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    Image image{.format = format, .extent = {extent.width, extent.height}};
    if (!AllocateImage(image_info, true, image)) {
        LOG_ERROR(Render_Vulkan, "GR2port: no memory for a {}x{}x{} {} volume", extent.width,
                  extent.height, extent.depth, vk::to_string(format));
        return {};
    }
    LogLarge(where, image.size,
             fmt::format("a {}x{}x{} {} volume", extent.width, extent.height, extent.depth,
                         vk::to_string(format)));
    const vk::ImageViewCreateInfo view_info{
        .image = image.image,
        .viewType = vk::ImageViewType::e3D,
        .format = format,
        .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
    };
    image.view = d.device.createImageView(view_info, nullptr, d.dispatch).value;
    Track(image.allocation, {.image = image.image, .view = image.view});
    return image;
}

Image Memory::CreateTexture(vk::Format format, vk::Extent2D extent, u32 levels,
                            vk::ComponentMapping mapping, bool cube, bool dedicated, bool moved,
                            bool fixed) {
    const u32 layers = cube ? 6 : 1;
    const VkImageCreateInfo image_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : VkImageCreateFlags{0},
        .imageType = VK_IMAGE_TYPE_2D,
        .format = static_cast<VkFormat>(format),
        .extent = {extent.width, extent.height, 1},
        .mipLevels = levels,
        .arrayLayers = layers,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    // Thousands of small textures share the allocator's blocks.
    Image image{.format = format, .extent = extent};
    bool pooled = fixed && !dedicated;
    if (!AllocateImage(image_info, dedicated, image, moved, &pooled)) {
        return {};
    }
    const vk::ImageViewCreateInfo view_info{
        .image = image.image,
        .viewType = cube ? vk::ImageViewType::eCube : vk::ImageViewType::e2D,
        .format = format,
        .components = mapping,
        .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, levels, 0, layers},
    };
    image.view = d.device.createImageView(view_info, nullptr, d.dispatch).value;
    Track(image.allocation, {.image = image.image, .view = image.view, .fixed_pool = pooled});
    return image;
}

bool Memory::AllocateImage(const VkImageCreateInfo& image_info, bool dedicated, Image& image,
                           bool moved, bool* fixed, bool lends) {
    VmaAllocationCreateInfo allocation_info{
        .flags = dedicated ? VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT
                 : moved   ? VMA_ALLOCATION_CREATE_NEVER_ALLOCATE_BIT
                           : 0u,
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
        .memoryTypeBits = TypesWithRoom(ImageBytes(image_info)),
    };
    if (lends) {
        // Memory dedicated to one image takes no other.
        allocation_info.flags |= VMA_ALLOCATION_CREATE_CAN_ALIAS_BIT;
    }
    if (fixed != nullptr && *fixed) {
        allocation_info.pool = fixed_pool;
    }
    VkImage handle = VK_NULL_HANDLE;
    VmaAllocationInfo result{};
    VkResult made = vmaCreateImage(allocator, &image_info, &allocation_info, &handle,
                                   &image.allocation, &result);
    if (made != VK_SUCCESS && allocation_info.pool != VK_NULL_HANDLE) {
        // An image the pool's memory type does not take.
        allocation_info.pool = VK_NULL_HANDLE;
        made = vmaCreateImage(allocator, &image_info, &allocation_info, &handle, &image.allocation,
                              &result);
    }
    if (fixed != nullptr) {
        *fixed = allocation_info.pool != VK_NULL_HANDLE;
    }
    if (moved && made == VK_SUCCESS && Drained(image.allocation)) {
        vmaDestroyImage(allocator, handle, image.allocation);
        made = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    if (moved && made != VK_SUCCESS) {
        return false;
    }
    if (made != VK_SUCCESS && allocation_info.memoryTypeBits != 0) {
        // No memory type of a heap with room takes this image.
        allocation_info.memoryTypeBits = 0;
        made = vmaCreateImage(allocator, &image_info, &allocation_info, &handle, &image.allocation,
                              &result);
    }
    if (made != VK_SUCCESS) {
        LogFailure(made);
        return false;
    }
    image.image = handle;
    image.size = result.size;
    return true;
}

void Memory::Destroy(Image& image) {
    if (image.view) {
        d.device.destroyImageView(image.view, nullptr, d.dispatch);
    }
    if (image.lender != nullptr) {
        {
            std::scoped_lock lock{live_mutex};
            borrowers.erase(static_cast<VkImage>(image.image));
        }
        d.device.destroyImage(image.image, nullptr, d.dispatch);
    } else if (image.allocation != nullptr) {
        Forget(image.allocation);
        vmaDestroyImage(allocator, image.image, image.allocation);
    }
    image = {};
}

void Memory::Track(VmaAllocation allocation, Live made) {
    VmaAllocationInfo2 info{};
    vmaGetAllocationInfo2(allocator, allocation, &info);
    if (!info.dedicatedMemory) {
        made.block = info.allocationInfo.deviceMemory;
        made.bytes = info.allocationInfo.size;
    }
    std::scoped_lock lock{live_mutex};
    live.emplace(allocation, made);
    if (made.block != VK_NULL_HANDLE) {
        BlockUse& use = blocks[made.block];
        use.bytes += made.bytes;
        use.size = info.blockSize;
        use.fixed += !made.movable;
        use.type = info.allocationInfo.memoryType;
        use.fixed_pool = made.fixed_pool;
    }
}

void Memory::Forget(VmaAllocation allocation) {
    std::scoped_lock lock{live_mutex};
    lent.erase(allocation);
    const auto it = live.find(allocation);
    if (it == live.end()) {
        return;
    }
    const Live& made = it->second;
    if (const auto block = blocks.find(made.block); block != blocks.end()) {
        block->second.bytes -= made.bytes;
        block->second.fixed -= !made.movable;
        if (block->second.bytes == 0) {
            blocks.erase(block);
        }
    }
    live.erase(it);
}

void Memory::Movable(VmaAllocation allocation) {
    std::scoped_lock lock{live_mutex};
    if (const auto it = live.find(allocation); it != live.end() && !it->second.movable) {
        it->second.movable = true;
        if (const auto block = blocks.find(it->second.block); block != blocks.end()) {
            block->second.fixed--;
        }
    }
}

bool Memory::ChooseDrained() {
    std::scoped_lock lock{live_mutex};
    // A block drained before that held as much since passes for one that may empty.
    std::erase_if(stuck, [&](const auto& block) {
        const auto it = blocks.find(block.first);
        return it == blocks.end() || it->second.bytes < block.second;
    });
    if (const auto it = blocks.find(drained); it != blocks.end()) {
        stuck.emplace_back(drained, it->second.bytes);
    }
    // The free room of the other blocks of its memory type must hold what the drained one does.
    std::array<u64, VK_MAX_MEMORY_TYPES> room{};
    for (const auto& [memory, use] : blocks) {
        room[use.type] += use.fixed_pool ? 0 : use.size - use.bytes;
    }
    drained = VK_NULL_HANDLE;
    u64 least = ~u64{0};
    for (const auto& [memory, use] : blocks) {
        const bool passed =
            std::ranges::any_of(stuck, [&](const auto& block) { return block.first == memory; });
        if (use.fixed == 0 && !passed && use.bytes <= use.size / 8 * 7 &&
            use.bytes <= room[use.type] - (use.size - use.bytes) && use.bytes < least) {
            drained = memory;
            least = use.bytes;
        }
    }
    if (drained == VK_NULL_HANDLE) {
        stuck.clear();
        return false;
    }
    drains++;
    return true;
}

bool Memory::Drained(VmaAllocation allocation) const {
    if (drained == VK_NULL_HANDLE) {
        return false;
    }
    VmaAllocationInfo info{};
    vmaGetAllocationInfo(allocator, allocation, &info);
    return info.deviceMemory == drained;
}

void Memory::DestroyAll() {
    std::scoped_lock lock{live_mutex};
    for (const auto& [image, view] : borrowers) {
        d.device.destroyImageView(view, nullptr, d.dispatch);
        d.device.destroyImage(image, nullptr, d.dispatch);
    }
    borrowers.clear();
    lent.clear();
    for (const auto& [allocation, made] : live) {
        if (made.view) {
            d.device.destroyImageView(made.view, nullptr, d.dispatch);
        }
        if (made.image) {
            vmaDestroyImage(allocator, made.image, allocation);
        } else {
            vmaDestroyBuffer(allocator, made.buffer, allocation);
        }
    }
    live.clear();
    blocks.clear();
    if (staging_pool != VK_NULL_HANDLE) {
        vmaDestroyPool(allocator, staging_pool);
        staging_pool = VK_NULL_HANDLE;
    }
    if (fixed_pool != VK_NULL_HANDLE) {
        vmaDestroyPool(allocator, fixed_pool);
        fixed_pool = VK_NULL_HANDLE;
    }
    vmaDestroyAllocator(allocator);
    allocator = nullptr;
}

} // namespace Gr2Port
