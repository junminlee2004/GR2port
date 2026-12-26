// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <cstddef>

#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "core/game_check/game_patches.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/shadow_distance.h"

namespace Gr2Port::ShadowDistance {

namespace {

// FUN_01421f60, with the scene's parameters in rax: mov ecx, [rax + 0x50]; mov [0x1c81fdc], ecx
// copies where the far shadow map ends. The code before it stored where the first two cascades
// end, [rax + 0x48] and the larger of it and [rax + 0x4c], at 0x1c81fe0 and 0x1c81fe4; only this
// function reads them. The code after it stores the end times [rax + 0x58] at 0x1c81b58, copies
// [rax + 0x54] to 0x1c81fd8 and the mode 2 casting distance [rax + 0x5c] to 0x1c81fd0, and leaves
// ecx and eax holding the last two.
constexpr Hooks::Entry Copy{0x1422033, 9, {0x8b, 0x48, 0x50, 0x89, 0x0d, 0xa0, 0xff, 0x85, 0x00}};
constexpr VAddr CopyNext = 0x142205f;
constexpr VAddr EndTimesShare = 0x1c81b58;
constexpr u32 WordAt = 0x1c81fd8 - EndTimesShare;
constexpr u32 EndAt = 0x1c81fdc - EndTimesShare;
constexpr u32 CastingAt = 0x1c81fd0 - EndTimesShare;
constexpr u32 FirstSplitAt = 0x1c81fe0 - EndTimesShare;
constexpr u32 SecondSplitAt = 0x1c81fe4 - EndTimesShare;

// At High and Max the first cascade ends twice as far as the game's and the second three times: the
// game's far map starts so near that the line where the maps meet shows on the ground.
constexpr float FirstSplitReach = 2.0f;
constexpr float SecondSplitReach = 3.0f;
// A cascade ends at most this share of the way to the next one's end, as the game's own test of
// its splits asks: a split at or past the next end leaves that cascade empty.
constexpr float SplitShare = 0.9f;

// FUN_014de070: vucomiss xmm1, [0x18c5680] compares a model's squared distance from the eye with
// 600 m squared, past which it casts no shadow.
constexpr Hooks::Entry Farthest{0x14de151, 8, {0xc5, 0xf8, 0x2e, 0x0d, 0x27, 0x75, 0x3e, 0x00}};
constexpr VAddr FarthestNext = Farthest.address + Farthest.size;
constexpr float FarthestSquared = 360000.0f;

// An island far from the player is one simple model (casting mode 2), which casts to 130 m in the
// game: past the 100 m where it takes the detailed models' place. A Far Environment Detail above
// 100% moves that place out, so there the simple model casts to 600 m as every other: an island's
// shadow would go out at once on the islands below it.
constexpr float FarIslandReach = 600.0f / 130.0f;

// FUN_014de070, for a model of casting mode 0: vmulss xmm0, xmm0, [0x18c5684] multiplies its
// squared radius by 20 squared, the squared distance past which it casts no shadow.
constexpr Hooks::Entry Radius{0x14de166, 8, {0xc5, 0xfa, 0x59, 0x05, 0x16, 0x75, 0x3e, 0x00}};
constexpr VAddr RadiusNext = Radius.address + Radius.size;
constexpr float RadiusSquared = 400.0f;
// Max casts the shadows of small props, which end at 20 radii, this many times as far.
constexpr float MaxRadiusReach = 4.0f;

// The stubs and their values take about 260 bytes.
constexpr size_t StubBytes = 384;

// What the stubs read: factors of the game's values, the two squared casting limits, SplitShare.
struct Values {
    float end;
    float casting;
    float farthest;
    float radius;
    float first_split;
    float second_split;
    float split_share;
};
Values* g_values = nullptr;
float g_distance = 1.0f;
float g_far_island_reach = 1.0f;
std::atomic<u32> g_simpler_from{Scene::Cascades - 1};

// The share of the casting distances a shadow quality keeps. Off draws no shadows, so the game
// may as well submit fewer casters.
float CastingShare(Settings::Quality quality) {
    switch (quality) {
    case Settings::Quality::Medium:
        return 0.75f;
    case Settings::Quality::Low:
    case Settings::Quality::Lowest:
    case Settings::Quality::Off:
        return 0.5f;
    default:
        return 1.0f;
    }
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the shadow distance's hooks");
        return;
    }
    const Settings::Graphics& graphics = Settings::Get().graphics;
    g_distance = static_cast<float>(graphics.shadow_distance) / 100.0f;
    c.align(16);
    Xbyak::Label values;
    c.L(values);
    g_values = reinterpret_cast<Values*>(const_cast<u8*>(c.getCurr()));
    for (size_t i = 0; i < sizeof(Values) / 4; i++) {
        c.dd(0);
    }
    g_far_island_reach = GamePatches::AreaMarginScale() > 1.0f ? FarIslandReach : 1.0f;
    // A nearer end would only make the same casters fill more of the far map's texels.
    g_values->end = std::max(g_distance, 1.0f);
    g_values->split_share = SplitShare;
    SetQuality(graphics.shadows);

    const void* copy = c.getCurr();
    // Each split grows by its factor up to SplitShare of the next end, and never below the
    // game's own. The code after the stub reads xmm0 and writes xmm1 to xmm3 first.
    const auto value = [&](size_t offset) {
        return dword[rip + values + static_cast<int>(offset)];
    };
    const auto split = [&](u32 at, size_t factor) {
        c.vmulss(xmm3, xmm2, value(offsetof(Values, split_share)));
        c.vmovss(xmm1, dword[rcx + at]);
        c.vmulss(xmm2, xmm1, value(factor));
        c.vminss(xmm2, xmm2, xmm3);
        c.vmaxss(xmm2, xmm1, xmm2);
        c.vmovss(dword[rcx + at], xmm2);
    };
    c.mov(rcx, module_base + EndTimesShare - Hooks::CodeBase);
    c.vmovss(xmm2, dword[rax + 0x50]);
    c.vmulss(xmm2, xmm2, value(offsetof(Values, end)));
    c.vmovss(dword[rcx + EndAt], xmm2);
    split(SecondSplitAt, offsetof(Values, second_split));
    split(FirstSplitAt, offsetof(Values, first_split));
    c.vmovss(xmm1, dword[rax + 0x54]);
    c.vmovss(dword[rcx + WordAt], xmm1);
    c.vmovss(xmm1, dword[rcx + EndAt]);
    c.vmulss(xmm1, xmm1, dword[rax + 0x58]);
    c.vmovss(dword[rcx], xmm1);
    c.vmovss(xmm1, dword[rax + 0x5c]);
    c.vmulss(xmm1, xmm1, dword[rip + values + static_cast<int>(offsetof(Values, casting))]);
    c.vmovss(dword[rcx + CastingAt], xmm1);
    c.mov(ecx, dword[rax + 0x54]);
    c.mov(eax, dword[rax + 0x5c]);
    c.jmp(Hooks::Code(module_base, CopyNext));

    const void* farthest = c.getCurr();
    c.vucomiss(xmm1, dword[rip + values + static_cast<int>(offsetof(Values, farthest))]);
    c.jmp(Hooks::Code(module_base, FarthestNext));

    const void* radius = c.getCurr();
    c.vmulss(xmm0, xmm0, dword[rip + values + static_cast<int>(offsetof(Values, radius))]);
    c.jmp(Hooks::Code(module_base, RadiusNext));

    if (!Hooks::Holds(module_base, Copy) || !Hooks::Holds(module_base, Farthest) ||
        !Hooks::Holds(module_base, Radius) ||
        Hooks::Replace(module_base, Copy, c, capacity, copy) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, Farthest, c, capacity, farthest) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, Radius, c, capacity, radius) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the shadow distances are not the expected code");
        return;
    }
    LOG_INFO(Render_Vulkan, "GR2port: shadow draw distance {}%", graphics.shadow_distance);
}

void SetQuality(Settings::Quality quality) {
    const bool lower = quality == Settings::Quality::Medium || quality == Settings::Quality::Low ||
                       quality == Settings::Quality::Lowest;
    g_simpler_from.store(Scene::Cascades - (lower ? 2 : 1), std::memory_order_relaxed);
    if (g_values == nullptr) {
        return;
    }
    const float share = g_distance * CastingShare(quality);
    const float reach = quality == Settings::Quality::Max ? MaxRadiusReach : 1.0f;
    std::atomic_ref<float>(g_values->casting)
        .store(share * g_far_island_reach, std::memory_order_relaxed);
    std::atomic_ref<float>(g_values->farthest)
        .store(FarthestSquared * share * share, std::memory_order_relaxed);
    std::atomic_ref<float>(g_values->radius)
        .store(RadiusSquared * share * share * reach * reach, std::memory_order_relaxed);
    const bool fine = quality == Settings::Quality::High || quality == Settings::Quality::Max;
    std::atomic_ref<float>(g_values->first_split)
        .store(fine ? FirstSplitReach : 1.0f, std::memory_order_relaxed);
    std::atomic_ref<float>(g_values->second_split)
        .store(fine ? SecondSplitReach : 1.0f, std::memory_order_relaxed);
}

u32 SimplerFrom() {
    return g_simpler_from.load(std::memory_order_relaxed);
}

} // namespace Gr2Port::ShadowDistance
