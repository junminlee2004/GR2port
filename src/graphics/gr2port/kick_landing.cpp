// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/kick_landing.h"

namespace Gr2Port::KickLanding {

namespace {

// Both are vcvttss2si rax, xmm0, right after a call: they make a timer's length in 1/75000 s. The
// game uses eax only.

// FUN_00884910, the impact: 17250 until Kat's gravity goes back.
constexpr Hooks::Entry GravityTime{0x884aac, 5, {0xc4, 0xe1, 0xfa, 0x2c, 0xc0}};
constexpr VAddr GravityTimeNext = GravityTime.address + GravityTime.size;
// The sixth 30 fps frame.
constexpr u32 GravityTicks = 15000;

// FUN_008807a0, the camera of the kick, whose stage is in ebx: 7500 to 15000 for the shake, longer
// the longer the kick was charged.
constexpr Hooks::Entry StageTime{0x880f73, 5, {0xc4, 0xe1, 0xfa, 0x2c, 0xc0}};
constexpr VAddr StageTimeNext = StageTime.address + StageTime.size;
constexpr u32 Shake = 5;
constexpr u32 WholeFrameTicks = 2500;

// The stubs.
constexpr size_t StubBytes = 96;

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    const auto code = [module_base](VAddr address) { return Hooks::Code(module_base, address); };
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the hooks of a Surge Kick's landing");
        return;
    }
    const void* gravity_time = c.getCurr();
    c.mov(eax, GravityTicks);
    c.jmp(code(GravityTimeNext));

    // A shake ends with a whole 30 fps frame.
    Xbyak::Label done;
    const void* stage_time = c.getCurr();
    c.vcvttss2si(rax, xmm0);
    c.cmp(ebx, Shake);
    c.jne(done);
    c.add(eax, WholeFrameTicks - 1);
    c.xor_(edx, edx);
    c.mov(ecx, WholeFrameTicks);
    c.div(ecx);
    c.imul(eax, eax, WholeFrameTicks);
    c.L(done);
    c.jmp(code(StageTimeNext));

    if (Hooks::Replace(module_base, GravityTime, c, capacity, gravity_time) !=
            Hooks::Result::Hooked ||
        Hooks::Replace(module_base, StageTime, c, capacity, stage_time) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: a Surge Kick's landing is not the expected code");
    }
}

} // namespace Gr2Port::KickLanding
