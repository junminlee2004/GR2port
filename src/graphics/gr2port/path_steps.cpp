// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/path_steps.h"
#include "graphics/gr2port/settings.h"

namespace Gr2Port::PathSteps {

namespace {

// FUN_00d06c90: vmovss xmm0, [StepLength] loads the step for the call after it, of FUN_00870180,
// which moves the point along the path.
constexpr Hooks::Entry Step{0xd06d99, 8, {0xc5, 0xfa, 0x10, 0x05, 0x77, 0x6f, 0xbb, 0x00}};
constexpr VAddr StepLength = 0x18bdd18;

// FUN_00cf3b50, with the way a character would come in this frame in xmm2: vucomiss xmm2,
// [LongestMove] compares it with 4, and the code after it shortens a longer way to 4, by the way in
// xmm2. The function does this in two places.
constexpr std::array<Hooks::Entry, 2> Moves{{
    {0xcf4a30, 8, {0xc5, 0xf8, 0x2e, 0x15, 0xe0, 0x91, 0xbc, 0x00}},
    {0xcf4c4d, 8, {0xc5, 0xf8, 0x2e, 0x15, 0xc3, 0x8f, 0xbc, 0x00}},
}};
constexpr VAddr LongestMove = 0x18bdc18;

// The frame rate patches' length of this frame in 30 fps frames, at most 1 above 30 fps and at
// most 2 below.
constexpr VAddr FrameShare = 0x1f7c600;

// The three stubs.
constexpr size_t StubBytes = 96;

} // namespace

bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the hooks of the steps along a path");
        return false;
    }
    const auto code = [module_base](VAddr address) { return Hooks::Code(module_base, address); };
    const void* stub = c.getCurr();
    c.vmovss(xmm0, dword[rip + code(StepLength)]);
    c.vmulss(xmm0, xmm0, dword[rip + code(FrameShare)]);
    c.jmp(code(Step.address + Step.size));
    if (Hooks::Replace(module_base, Step, c, capacity, stub) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the steps along a path are not the expected code");
        return false;
    }
    if (Settings::Get().game.frame_rate > 30) {
        return true;
    }
    for (const Hooks::Entry& move : Moves) {
        // The way becomes that of a 30 fps frame. The stub sets the flags for the jbe after it.
        const void* longest = c.getCurr();
        c.vdivss(xmm2, xmm2, dword[rip + code(FrameShare)]);
        c.vucomiss(xmm2, dword[rip + code(LongestMove)]);
        c.jmp(code(move.address + move.size));
        if (Hooks::Replace(module_base, move, c, capacity, longest) != Hooks::Result::Hooked) {
            LOG_ERROR(Render_Vulkan,
                      "GR2port: a character's longest move is not the expected code");
            return false;
        }
    }
    return true;
}

} // namespace Gr2Port::PathSteps
