// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <bit>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/crow_circle.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/hooks.h"

namespace Gr2Port::CrowCircle {

namespace {

// FUN_00d25930, with the angle's address in rax: vpermilps xmm11, xmm2, 0xd2, then mov r15d, [rax]
// loads the angle. The stub reads the angle through xmm11 before it runs the vpermilps.
constexpr Hooks::Entry Turn{0xd259b4, 9, {0xc4, 0x63, 0x79, 0x04, 0xda, 0xd2, 0x44, 0x8b, 0x38}};
constexpr VAddr TurnNext = Turn.address + Turn.size;

// FUN_011283f0, FUN_01127350 and FUN_0112ae40, with the size of the impulse toward the point, the
// ground or its owner's joint in xmm0: vpermilps xmm0, xmm0, 0 spreads it to the four lanes. The
// game tests the flags after it.
constexpr std::array Pulls{
    Hooks::Entry{0x1128968, 6, {0xc4, 0xe3, 0x79, 0x04, 0xc0, 0x00}},
    Hooks::Entry{0x1127805, 6, {0xc4, 0xe3, 0x79, 0x04, 0xc0, 0x00}},
    Hooks::Entry{0x112b3f8, 6, {0xc4, 0xe3, 0x79, 0x04, 0xc0, 0x00}},
};

// FUN_0112c0d0, with the distance the player moved since the last game step in xmm0: vucomiss
// xmm0, [StillDistance] compares it with 0.05, and the jae after it starts the count of the time
// the player stands still again. The code after it does not read xmm1.
constexpr Hooks::Entry Still{0x112c81b, 8, {0xc5, 0xf8, 0x2e, 0x05, 0xdd, 0x5d, 0x79, 0x00}};
constexpr VAddr StillDistance = 0x18c2600;
constexpr VAddr StillNext = Still.address + Still.size;

// The frames per second the turn, the impulse and the distance are made for.
constexpr float FrameRate = 30.0f;

// The stubs and their constant.
constexpr size_t StubBytes = 256;

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    const auto code = [module_base](VAddr address) { return Hooks::Code(module_base, address); };
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the crow's hooks");
        return;
    }
    Xbyak::Label frame_rate;
    const void* turn = c.getCurr();
    c.vmovss(xmm11, dword[rax]);
    c.vmulss(xmm11, xmm11, dword[rip + code(StepTime)]);
    c.vmulss(xmm11, xmm11, dword[rip + frame_rate]);
    c.vmovd(r15d, xmm11);
    c.vpermilps(xmm11, xmm2, 0xd2);
    c.jmp(code(TurnNext));
    // The stubs leave the flags alone.
    std::array<const void*, Pulls.size()> pulls;
    for (size_t i = 0; i < Pulls.size(); i++) {
        pulls[i] = c.getCurr();
        c.vmulss(xmm0, xmm0, dword[rip + code(StepTime)]);
        c.vmulss(xmm0, xmm0, dword[rip + frame_rate]);
        c.vpermilps(xmm0, xmm0, 0);
        c.jmp(code(Pulls[i].address + Pulls[i].size));
    }
    // The stub sets the flags for the jae.
    const void* still = c.getCurr();
    c.vmovss(xmm1, dword[rip + code(StepTime)]);
    c.vmulss(xmm1, xmm1, dword[rip + frame_rate]);
    c.vmulss(xmm1, xmm1, dword[rip + code(StillDistance)]);
    c.vucomiss(xmm0, xmm1);
    c.jmp(code(StillNext));
    c.L(frame_rate);
    c.dd(std::bit_cast<u32>(FrameRate));
    bool hooked = Hooks::Replace(module_base, Turn, c, capacity, turn) == Hooks::Result::Hooked;
    for (size_t i = 0; i < Pulls.size(); i++) {
        hooked &=
            Hooks::Replace(module_base, Pulls[i], c, capacity, pulls[i]) == Hooks::Result::Hooked;
    }
    hooked &= Hooks::Replace(module_base, Still, c, capacity, still) == Hooks::Result::Hooked;
    if (!hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the crow's code is not the expected code");
    }
}

} // namespace Gr2Port::CrowCircle
