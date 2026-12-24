// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "common/singleton.h"
#include "graphics/gr2port/game_memory.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/slide_motion.h"
#include "input/controller.h"

namespace Gr2Port::SlideMotion {

namespace {

// FUN_008b3860(slide, character), the slide's update of a frame.
constexpr Hooks::Entry SlideUpdate{0x8b3860, 6, Hooks::FramePrologue};

// The pads' records, which the game fills before the update: the character's own is number
// CharacterPad. Its left stick is the point x right, -y up on the circle of radius 1.
constexpr VAddr PadRecords = 0x1eeec80;
constexpr u64 PadRecordBytes = 0x900;
constexpr u64 PadLeftStick = 0x4e0;
constexpr u64 CharacterPad = 0x4dd0;

// The game's Motion Sensitivity, 1 by default.
constexpr VAddr MotionSensitivity = 0x1f2cacc;

// The lean that steers as far as the stick goes, and the one up to which a pad counts as level.
constexpr float Degree = std::numbers::pi_v<float> / 180.0f;
constexpr float FullLean = 30.0f * Degree;
constexpr float LevelLean = 3.0f * Degree;

VAddr g_module_base = 0;
std::atomic<bool> g_on{false};

void PS4_SYSV_ABI OnSlideUpdate(u32, const Hooks::Registers* registers, u64) {
    if (!g_on.load(std::memory_order_relaxed)) {
        return;
    }
    // Characters that the game moves have records past player 1's.
    const u32 pad = Load<u32>(registers->rsi + CharacterPad);
    if (pad != 0) {
        return;
    }
    const float lean = (*Common::Singleton<Input::GameControllers>::Instance())[0]->Lean();
    const float past_level = std::max(std::abs(lean) - LevelLean, 0.0f) / (FullLean - LevelLean);
    const float sensitivity = Load<float>(g_module_base + MotionSensitivity - Hooks::CodeBase);
    const u64 stick = Load<u64>(g_module_base + PadRecords - Hooks::CodeBase) + PadLeftStick;
    Store<float>(stick,
                 std::clamp(Load<float>(stick) - std::copysign(past_level * sensitivity, lean),
                            -1.0f, 1.0f));
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    g_module_base = module_base;
    Set(Settings::Get().mouse.slide_motion);
    if (!Hooks::Hooked(
            Hooks::ObserveEntry(module_base, SlideUpdate, c, capacity, &OnSlideUpdate, 0))) {
        LOG_ERROR(Render_Vulkan, "GR2port: the Gravity Slide's update is not the expected code");
    }
}

void Set(bool on) {
    g_on.store(on, std::memory_order_relaxed);
}

} // namespace Gr2Port::SlideMotion
