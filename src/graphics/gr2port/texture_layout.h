// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>

#include "graphics/amdgpu/resource.h"
#include "graphics/gr2port/memory.h"
#include "graphics/texture_cache/tile.h"

// How a texture's data lies in the game's memory, read from its T#, and the shaders that detile it.
namespace Gr2Port::Textures {

/// The detile parameters lead each staging buffer; the texture data follows.
inline constexpr u64 ParamsBytes = 256;

/// The layout of a texture's data, and of an image from one of its levels on.
struct Layout {
    vk::Format format;
    vk::ComponentMapping mapping;
    /// The size of the data's first level, and of the image's.
    vk::Extent2D extent;
    vk::Extent2D image_extent;
    /// The levels of the data; the data level the image starts at, its offset and the bytes from
    /// it on; the image's levels (at most a full chain) and layers.
    u32 data_levels;
    u32 first;
    u32 base;
    u32 bytes;
    u32 levels;
    u32 layers;
    u32 bits;
    bool block;
    AmdGpu::TileMode tile_mode;
    u32 size;
    u32 micro_tiled_mips;
    std::array<VideoCore::MipInfo, VideoCore::MAX_MIPS> mips;
};

bool Tiled(AmdGpu::TileMode tile_mode);
bool IsCube(const AmdGpu::Image& sharp);

/// The checks on a T# that need no layout: a single 2D image or a single cube, with a tiling and
/// format the renderer converts.
bool SingleImage(const AmdGpu::Image& sharp);

/// Whether the renderer converts the T#'s tiling, format and component order.
bool Convertible(const AmdGpu::Image& sharp);

/// The first data level no larger than cap, of data of extent with levels levels.
u32 FirstFor(vk::Extent2D extent, u32 levels, u32 cap);

/// The image's extent and levels from data level first on: at most a full chain.
vk::Extent2D ExtentFrom(vk::Extent2D extent, u32 first);
u32 LevelsFrom(vk::Extent2D extent, u32 data_levels, u32 first);

/// The layout of the data, and of an image from data level first on.
Layout ReadLayout(const AmdGpu::Image& sharp, u32 first);

/// Makes the detile shaders' pipelines.
bool CreateDetile(const Device& d);

/// Records the detile of the staging buffer's texture data into scratch.
void RecordDetile(const Device& device, vk::CommandBuffer cmd, const Layout& layout,
                  Buffer& staging, Buffer& scratch, u32 bank_swizzle);

} // namespace Gr2Port::Textures
