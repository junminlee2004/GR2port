// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The Android build leaves out FSR 3.1.6 frame generation and the FSR 4 provider: it offers
// neither (Settings::Offered). These stand in for the calls the upscaler and frame generation make
// into them, which then never run, and report each one as unsupported.

#include "graphics/renderer_vulkan/vk_common.h"

#include "graphics/gr2_fsr3/fsr4_lite_bridge.h"

#include <ffx_vk_fsr3_3_1_5_bridge.h>

namespace {

constexpr Gr2Fsr4Status Fsr4Unsupported{GR2_FSR4_STAGE_BACKEND, VK_ERROR_FEATURE_NOT_PRESENT, 0};

} // namespace

extern "C" {

FfxVkFsr3_3_1_6FrameGenerationResult ffxVkFsr3_3_1_6FrameGenerationContextCreate(
    const FfxVkFsr3_3_1_6FrameGenerationCreateInfo*,
    FfxVkFsr3_3_1_6FrameGenerationContext** context) {
    *context = nullptr;
    return FFX_VK_FSR3_3_1_6_FRAMEGEN_ERROR_BACKEND;
}

FfxVkFsr3_3_1_6FrameGenerationResult ffxVkFsr3_3_1_6FrameGenerationContextRecordPrepare(
    FfxVkFsr3_3_1_6FrameGenerationContext*, const FfxVkFsr3_3_1_6FrameGenerationPrepareInfo*) {
    return FFX_VK_FSR3_3_1_6_FRAMEGEN_ERROR_BACKEND;
}

FfxVkFsr3_3_1_6FrameGenerationResult ffxVkFsr3_3_1_6FrameGenerationContextRecordDispatch(
    FfxVkFsr3_3_1_6FrameGenerationContext*, const FfxVkFsr3_3_1_6FrameGenerationDispatchInfo*) {
    return FFX_VK_FSR3_3_1_6_FRAMEGEN_ERROR_BACKEND;
}

FfxVkFsr3_3_1_6FrameGenerationResult ffxVkFsr3_3_1_6FrameGenerationContextRetireFrame(
    FfxVkFsr3_3_1_6FrameGenerationContext*, uint64_t) {
    return FFX_VK_FSR3_3_1_6_FRAMEGEN_ERROR_BACKEND;
}

void ffxVkFsr3_3_1_6FrameGenerationContextDestroy(FfxVkFsr3_3_1_6FrameGenerationContext*) {}

bool Gr2Fsr4GetAssetNames(uint32_t, uint32_t, uint32_t, Gr2Fsr4AssetNames*) {
    return false;
}

uint64_t Gr2Fsr4ScratchBytes(uint32_t, uint32_t) {
    return 0;
}

int32_t Gr2Fsr4ValidateShader(const Gr2Fsr4Shader*, uint32_t) {
    return VK_ERROR_FEATURE_NOT_PRESENT;
}

Gr2Fsr4Status Gr2Fsr4Create(const Gr2Fsr4CreateInfo*, Gr2Fsr4Context** context) {
    *context = nullptr;
    return Fsr4Unsupported;
}

Gr2Fsr4Status Gr2Fsr4Dispatch(Gr2Fsr4Context*, const Gr2Fsr4DispatchInfo*) {
    return Fsr4Unsupported;
}

int32_t Gr2Fsr4Retire(Gr2Fsr4Context*, uint64_t) {
    return 0;
}

void Gr2Fsr4Destroy(Gr2Fsr4Context*) {}

} // extern "C"
