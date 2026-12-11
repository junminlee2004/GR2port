// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <cmath>

#include "common/logging/log.h"
#include "graphics/gr2port/dynamic_resolution.h"

namespace Gr2Port::DynamicResolution {

namespace {

// The share of the target's frame time the scene may take on the GPU; the rest is the screen's
// drawing and the presents.
constexpr float BudgetShare = 0.9f;
// The scale rises while a frame's scene takes less than this share of the budget, toward the scale
// that would take RiseShare of it.
constexpr float QuietShare = 0.85f;
constexpr float RiseShare = 0.95f;
// The most the scale falls from a frame's in one step, and rises in one step.
constexpr float MostFall = 0.8f;
constexpr float RiseStep = 0.01f;

std::atomic<float> g_scale{1.0f};
// The scene's GPU time per frame the scale aims under, in milliseconds; 0 while off.
float g_budget_ms = 0.0f;
float g_least = Settings::DynamicResolutionLeast;

// The scene's GPU time per frame for target; 0 for Off.
float Budget(Settings::DynamicResolution target) {
    const float fps = target == Settings::DynamicResolution::Fps30    ? 30.0f
                      : target == Settings::DynamicResolution::Fps60  ? 60.0f
                      : target == Settings::DynamicResolution::Fps120 ? 120.0f
                      : target == Settings::DynamicResolution::Fps144 ? 144.0f
                                                                      : 0.0f;
    return fps > 0.0f ? BudgetShare * 1000.0f / fps : 0.0f;
}

} // namespace

void Start(Settings::DynamicResolution target, float least) {
    g_budget_ms = Budget(target);
    g_least = std::clamp(least, Settings::DynamicResolutionLeast, 1.0f);
    g_scale.store(1.0f, std::memory_order_relaxed);
    if (g_budget_ms > 0.0f) {
        LOG_INFO(Render_Vulkan,
                 "GR2port dynamic resolution: {:.0f} FPS target, the scene within {:.1f} ms on the "
                 "GPU, at {:.2f} to 1 of the resolution",
                 BudgetShare * 1000.0f / g_budget_ms, g_budget_ms, g_least);
    }
}

void Retarget(Settings::DynamicResolution target) {
    if (g_budget_ms > 0.0f && target != Settings::DynamicResolution::Off) {
        g_budget_ms = Budget(target);
    }
}

bool On() {
    return g_budget_ms > 0.0f;
}

float Scale() {
    return g_scale.load(std::memory_order_relaxed);
}

void Measure(float scene_ms, float scale) {
    if (g_budget_ms == 0.0f || !(scene_ms > 0.0f) || !(scale > 0.0f)) {
        return;
    }
    // The measures come a few frames late: each moves the scale from the one its frame drew at.
    // The scene's time falls with its pixels, the square of the scale, but for its passes that do
    // not, so a step toward the budget lands short of it.
    float next = g_scale.load(std::memory_order_relaxed);
    if (scene_ms > g_budget_ms) {
        const float fit = scale * std::sqrt(g_budget_ms / scene_ms);
        next = std::min(next, std::max(fit, scale * MostFall));
    } else if (scene_ms < QuietShare * g_budget_ms) {
        const float fit = scale * std::sqrt(RiseShare * g_budget_ms / scene_ms);
        next = std::max(next, std::min(next + RiseStep, fit));
    }
    g_scale.store(std::clamp(next, g_least, 1.0f), std::memory_order_relaxed);
}

vk::Extent2D FrameExtent(vk::Extent2D full, float scale) {
    if (!(scale < 1.0f)) {
        return full;
    }
    const auto side = [scale](u32 length) {
        return std::max(static_cast<u32>(std::lround(static_cast<float>(length) * scale)), 1u);
    };
    return {side(full.width), side(full.height)};
}

} // namespace Gr2Port::DynamicResolution
