// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <bit>
#include <cstring>
#include <span>

#include "common/logging/log.h"
#include "graphics/amdgpu/pixel_format.h"
#include "graphics/amdgpu/tiling.h"
#include "graphics/gr2port/pipeline.h"
#include "graphics/gr2port/texture_layout.h"
#include "graphics/host_shaders/tiling_macro_128_comp.h"
#include "graphics/host_shaders/tiling_macro_16_comp.h"
#include "graphics/host_shaders/tiling_macro_16_words_comp.h"
#include "graphics/host_shaders/tiling_macro_32_comp.h"
#include "graphics/host_shaders/tiling_macro_64_comp.h"
#include "graphics/host_shaders/tiling_macro_8_comp.h"
#include "graphics/host_shaders/tiling_macro_8_words_comp.h"
#include "graphics/host_shaders/tiling_micro_128_comp.h"
#include "graphics/host_shaders/tiling_micro_16_comp.h"
#include "graphics/host_shaders/tiling_micro_16_words_comp.h"
#include "graphics/host_shaders/tiling_micro_32_comp.h"
#include "graphics/host_shaders/tiling_micro_64_comp.h"
#include "graphics/host_shaders/tiling_micro_8_comp.h"
#include "graphics/host_shaders/tiling_micro_8_words_comp.h"
#include "graphics/renderer_vulkan/liverpool_to_vk.h"

namespace Gr2Port::Textures {

namespace {

// The tilings the detile shaders convert, and the bits per pixel or block of each shader.
constexpr std::array<AmdGpu::TileMode, 4> TileModes{
    AmdGpu::TileMode::Display1DThin,
    AmdGpu::TileMode::Display2DThin,
    AmdGpu::TileMode::Thin1DThin,
    AmdGpu::TileMode::Thin2DThin,
};
constexpr std::array<u32, 5> BlockBits{8, 16, 32, 64, 128};

// The detile shaders' parameters (host_shaders/tiling.comp). For block-compressed formats the
// pitch and height count blocks.
struct TilingParams {
    u32 bank_swizzle;
    u32 micro_tiled_mips;
    u32 num_mips;
    std::array<VideoCore::MipInfo, VideoCore::MAX_MIPS> mips;
};
static_assert(sizeof(TilingParams) <= ParamsBytes);

vk::DescriptorSetLayout g_detile_set_layout;
vk::PipelineLayout g_detile_layout;
// Indexed by the position in TileModes and in BlockBits.
std::array<std::array<vk::Pipeline, BlockBits.size()>, TileModes.size()> g_detile{};

namespace LiverpoolToVK = Vulkan::LiverpoolToVK;

// The table lookup of LiverpoolToVK::SurfaceFormat, which asserts on unknown formats.
vk::Format SurfaceFormat(const AmdGpu::Image& sharp) {
    return LiverpoolToVK::surface_format_table[LiverpoolToVK::GetSurfaceFormatTableIndex(
        sharp.GetDataFmt(), sharp.GetNumberFmt())];
}

bool ValidSwizzle(AmdGpu::CompSwizzle swizzle) {
    const u32 raw = static_cast<u32>(swizzle);
    return raw <= 1 || (raw >= 4 && raw <= 7);
}

vk::Pipeline DetilePipeline(const Layout& layout) {
    const auto mode = std::ranges::find(TileModes, layout.tile_mode);
    const auto bits = std::ranges::find(BlockBits, layout.bits);
    return g_detile[mode - TileModes.begin()][bits - BlockBits.begin()];
}

} // namespace

bool Tiled(AmdGpu::TileMode tile_mode) {
    return tile_mode != AmdGpu::TileMode::DisplayLinearAligned;
}

bool IsCube(const AmdGpu::Image& sharp) {
    return sharp.GetType() == AmdGpu::ImageType::Cube;
}

bool SingleImage(const AmdGpu::Image& sharp) {
    const bool single =
        IsCube(sharp) ? sharp.depth == 0
                      : sharp.GetType() == AmdGpu::ImageType::Color2D && sharp.NumLayers() == 1;
    return single && sharp.base_level == 0 && sharp.alt_tile_mode == 0 && sharp.Address() != 0;
}

bool Convertible(const AmdGpu::Image& sharp) {
    const AmdGpu::TileMode tile_mode = sharp.GetTileMode();
    if (Tiled(tile_mode) && std::ranges::find(TileModes, tile_mode) == TileModes.end()) {
        return false;
    }
    const u32 data_format = static_cast<u32>(sharp.GetDataFmt());
    const u32 number_format = static_cast<u32>(sharp.GetNumberFmt());
    if (data_format >= 64 || number_format >= 16) {
        return false;
    }
    const auto format = SurfaceFormat(sharp);
    const AmdGpu::CompMapping select = sharp.DstSelect();
    return format != vk::Format::eUndefined &&
           std::ranges::find(BlockBits, AmdGpu::NumBitsPerBlock(sharp.GetDataFmt())) !=
               BlockBits.end() &&
           ValidSwizzle(select.r) && ValidSwizzle(select.g) && ValidSwizzle(select.b) &&
           ValidSwizzle(select.a);
}

u32 FirstFor(vk::Extent2D extent, u32 levels, u32 cap) {
    u32 first = 0;
    while (first + 1 < levels && std::max(extent.width, extent.height) >> first > cap) {
        first++;
    }
    return first;
}

vk::Extent2D ExtentFrom(vk::Extent2D extent, u32 first) {
    return {std::max(extent.width >> first, 1u), std::max(extent.height >> first, 1u)};
}

u32 LevelsFrom(vk::Extent2D extent, u32 data_levels, u32 first) {
    const vk::Extent2D image = ExtentFrom(extent, first);
    return std::min<u32>(data_levels - first, std::bit_width(std::max(image.width, image.height)));
}

Layout ReadLayout(const AmdGpu::Image& sharp, u32 first) {
    Layout layout{};
    layout.format = SurfaceFormat(sharp);
    layout.mapping = LiverpoolToVK::ComponentMapping(sharp.DstSelect());
    layout.extent = {static_cast<u32>(sharp.width) + 1, static_cast<u32>(sharp.height) + 1};
    layout.data_levels = std::max(sharp.NumLevels(), 1u);
    layout.first = std::min(first, layout.data_levels - 1);
    layout.image_extent = ExtentFrom(layout.extent, layout.first);
    layout.levels = LevelsFrom(layout.extent, layout.data_levels, layout.first);
    layout.layers = IsCube(sharp) ? 6 : 1;
    layout.bits = AmdGpu::NumBitsPerBlock(sharp.GetDataFmt());
    layout.block = AmdGpu::IsBlockCoded(sharp.GetDataFmt());
    layout.tile_mode = sharp.GetTileMode();
    // The data can hold more layers than the image: padding rounds their count to a power of 2.
    VideoCore::ComputeImageSize(sharp.Pitch(), layout.extent.height, 1, layout.data_levels,
                                sharp.NumLayers(), layout.bits, 1, layout.block, sharp.pow2pad != 0,
                                false, layout.tile_mode, AmdGpu::GetArrayMode(layout.tile_mode),
                                &layout.size, &layout.micro_tiled_mips, layout.mips.data());
    layout.base = layout.mips[layout.first].offset;
    layout.bytes = layout.size - layout.base;
    return layout;
}

void RecordDetile(const Device& device, vk::CommandBuffer cmd, const Layout& layout,
                  Buffer& staging, Buffer& scratch, u32 bank_swizzle) {
    TilingParams params{
        .bank_swizzle = bank_swizzle,
        .micro_tiled_mips = layout.micro_tiled_mips >> layout.first,
        .num_mips = layout.data_levels - layout.first,
    };
    // The staging buffer holds the data from the first converted level on.
    for (u32 mip = 0; mip < params.num_mips; mip++) {
        params.mips[mip] = layout.mips[layout.first + mip];
        params.mips[mip].offset -= layout.base;
        if (layout.block) {
            params.mips[mip].pitch = std::max<u16>((params.mips[mip].pitch + 3) / 4, 1);
            params.mips[mip].height = std::max<u16>((params.mips[mip].height + 3) / 4, 1);
        }
    }
    std::memcpy(staging.mapped, &params, sizeof(params));
    const vk::DescriptorBufferInfo tiled{staging.buffer, ParamsBytes, layout.bytes};
    const vk::DescriptorBufferInfo linear{scratch.buffer, 0, layout.bytes};
    const vk::DescriptorBufferInfo uniform{staging.buffer, 0, sizeof(params)};
    const std::array<vk::WriteDescriptorSet, 3> writes{{
        {.dstBinding = 0,
         .descriptorCount = 1,
         .descriptorType = vk::DescriptorType::eStorageBuffer,
         .pBufferInfo = &tiled},
        {.dstBinding = 1,
         .descriptorCount = 1,
         .descriptorType = vk::DescriptorType::eStorageBuffer,
         .pBufferInfo = &linear},
        {.dstBinding = 2,
         .descriptorCount = 1,
         .descriptorType = vk::DescriptorType::eUniformBuffer,
         .pBufferInfo = &uniform},
    }};
    const auto& dl = device.dispatch;
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, DetilePipeline(layout), dl);
    cmd.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, g_detile_layout, 0, writes, dl);
    // One invocation per pixel or block, 64 per group; tiled sizes are whole 8x8 tiles.
    cmd.dispatch(layout.bytes / (layout.bits / 8) / 64, 1, 1, dl);
}

bool CreateDetile(const Device& d) {
    const auto& dl = d.dispatch;
    const std::array<vk::DescriptorSetLayoutBinding, 3> bindings{{
        {0, vk::DescriptorType::eStorageBuffer, 1, vk::ShaderStageFlagBits::eCompute},
        {1, vk::DescriptorType::eStorageBuffer, 1, vk::ShaderStageFlagBits::eCompute},
        {2, vk::DescriptorType::eUniformBuffer, 1, vk::ShaderStageFlagBits::eCompute},
    }};
    g_detile_set_layout = CreatePushSetLayout(d, bindings);
    g_detile_layout =
        d.device
            .createPipelineLayout({.setLayoutCount = 1, .pSetLayouts = &g_detile_set_layout},
                                  nullptr, dl)
            .value;
    if (!g_detile_set_layout || !g_detile_layout) {
        return false;
    }
    // By the position in BlockBits. The WORDS programs are for a GPU without storage buffer
    // access of 8 or 16 bits.
    struct Programs {
        std::span<const u32> micro;
        std::span<const u32> macro;
    };
    const std::array<Programs, BlockBits.size()> programs{{
        d.storage_8bit ? Programs{TILING_MICRO_8_COMP, TILING_MACRO_8_COMP}
                       : Programs{TILING_MICRO_8_WORDS_COMP, TILING_MACRO_8_WORDS_COMP},
        d.storage_16bit ? Programs{TILING_MICRO_16_COMP, TILING_MACRO_16_COMP}
                        : Programs{TILING_MICRO_16_WORDS_COMP, TILING_MACRO_16_WORDS_COMP},
        Programs{TILING_MICRO_32_COMP, TILING_MACRO_32_COMP},
        Programs{TILING_MICRO_64_COMP, TILING_MACRO_64_COMP},
        Programs{TILING_MICRO_128_COMP, TILING_MACRO_128_COMP},
    }};
    for (size_t m = 0; m < TileModes.size(); m++) {
        const AmdGpu::TileMode tile_mode = TileModes[m];
        const AmdGpu::ArrayMode array_mode = AmdGpu::GetArrayMode(tile_mode);
        const auto micro_tile_mode = AmdGpu::GetMicroTileMode(tile_mode);
        const bool macro = AmdGpu::IsMacroTiled(array_mode);
        for (size_t b = 0; b < BlockBits.size(); b++) {
            const u32 bits = BlockBits[b];
            // The emulator's specialisation of host_shaders/tiling.comp for one sample, detiling.
            std::array<u32, 12> constants{1, static_cast<u32>(micro_tile_mode),
                                          AmdGpu::GetMicroTileThickness(array_mode), 0};
            if (macro) {
                const auto macro_tile_mode = AmdGpu::CalculateMacrotileMode(tile_mode, bits, 1);
                constants[4] = static_cast<u32>(array_mode);
                constants[5] = static_cast<u32>(AmdGpu::GetPipeConfig(tile_mode));
                constants[6] = AmdGpu::GetBankWidth(macro_tile_mode);
                constants[7] = AmdGpu::GetBankHeight(macro_tile_mode);
                constants[8] = AmdGpu::GetNumBanks(macro_tile_mode);
                constants[9] = std::bit_width(constants[8]) - 1;
                constants[10] =
                    AmdGpu::CalculateTileSplit(tile_mode, array_mode, micro_tile_mode, bits);
                constants[11] = AmdGpu::GetMacrotileAspect(macro_tile_mode);
            }
            const std::span<const u32> code = macro ? programs[b].macro : programs[b].micro;
            std::array<vk::SpecializationMapEntry, 12> entries{};
            for (u32 i = 0; i < entries.size(); i++) {
                entries[i] = {i, i * static_cast<u32>(sizeof(u32)), sizeof(u32)};
            }
            const u32 count = macro ? 12 : 4;
            const vk::SpecializationInfo specialization{
                .mapEntryCount = count,
                .pMapEntries = entries.data(),
                .dataSize = count * sizeof(u32),
                .pData = constants.data(),
            };
            const vk::ShaderModule module =
                d.device
                    .createShaderModule({.codeSize = code.size_bytes(), .pCode = code.data()},
                                        nullptr, dl)
                    .value;
            const vk::ComputePipelineCreateInfo info{
                .stage = {.stage = vk::ShaderStageFlagBits::eCompute,
                          .module = module,
                          .pName = "main",
                          .pSpecializationInfo = &specialization},
                .layout = g_detile_layout,
            };
            const PipelineBuildNote note{"detile compute", code};
            const auto [result, pipeline] = d.device.createComputePipeline({}, info, nullptr, dl);
            d.device.destroyShaderModule(module, nullptr, dl);
            if (result != vk::Result::eSuccess) {
                LOG_ERROR(Render_Vulkan, "GR2port: no detile pipeline for tile mode {}, {} bits",
                          static_cast<u32>(tile_mode), bits);
                return false;
            }
            g_detile[m][b] = pipeline;
        }
    }
    return true;
}

} // namespace Gr2Port::Textures
