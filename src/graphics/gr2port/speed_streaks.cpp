// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/speed_streaks.h"

namespace Gr2Port::SpeedStreaks {

namespace {

// FUN_00901720, Kat's effects: vsubps xmm2, xmm0, [rdi + 0x1950] makes her way since the last
// frame. The code after it writes xmm3 before it reads it.
constexpr Hooks::Entry Way{0x904500, 8, {0xc5, 0xf8, 0x5c, 0x97, 0x50, 0x19, 0x00, 0x00}};
constexpr VAddr WayNext = Way.address + Way.size;
constexpr int LastPlace = 0x1950;

// The stub.
constexpr size_t StubBytes = 64;

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the speed streaks' hook");
        return;
    }
    const void* way = c.getCurr();
    c.vsubps(xmm2, xmm0, ptr[rdi + LastPlace]);
    c.vbroadcastss(xmm3, dword[rip + Hooks::Code(module_base, FrameShare)]);
    c.vdivps(xmm2, xmm2, xmm3);
    c.jmp(Hooks::Code(module_base, WayNext));
    if (Hooks::Replace(module_base, Way, c, capacity, way) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: Kat's speed streaks are not the expected code");
    }
}

} // namespace Gr2Port::SpeedStreaks
