// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <bit>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/water_splashes.h"

namespace Gr2Port::WaterSplashes {

namespace {

// FUN_01527a30's loop over the feet, for a fast foot, with the foot's number in r13 and the
// splash's maker in rdi: test rdi, rdi; je 0x152a5a0 goes on to the next foot without a splash
// when there is no maker. Both ways on write rax and xmm0 before they read them.
constexpr Hooks::Entry Feet{0x1529f18, 9, {0x48, 0x85, 0xff, 0x0f, 0x84, 0x7f, 0x06, 0x00, 0x00}};
constexpr VAddr FeetSplash = 0x1529f21;
constexpr VAddr FeetNext = 0x152a5a0;

// FUN_01527a30's path for a single point, Kat's body, the same for a fast point: test rdi, rdi;
// je 0x152acc0. The byte at rbp - 0x510 tells if that point was in the water in the last frame.
constexpr Hooks::Entry Point{0x152a695, 9, {0x48, 0x85, 0xff, 0x0f, 0x84, 0x22, 0x06, 0x00, 0x00}};
constexpr VAddr PointSplash = 0x152a69e;
constexpr VAddr PointNext = 0x152acc0;
constexpr int PointWasIn = 0x510;

// The splash that Kat makes as she goes into or out of the water, for her speed at +0x4bc0:
// vmulps xmm0, xmm0, [0.2, 1, 0.2, 0] weighs that speed. The states' number is at +0x250, +0x10.
constexpr Hooks::Entry Crossing{0x152b2c9, 8, {0xc5, 0xf8, 0x59, 0x05, 0xef, 0x70, 0x37, 0x00}};
constexpr VAddr CrossingNext = Crossing.address + Crossing.size;
constexpr VAddr CrossingWeights = 0x18a23c0;
constexpr int States = 0x250;
constexpr int State = 0x10;
constexpr int Landing = 6;
constexpr int FallSpeed = 0x50e0;

// The frames per second the splashes are made for.
constexpr float SplashRate = 30.0f;

// The share of a splash that each fast point holds: the two feet, then the single point.
std::array<float, 3> g_shares{};
constexpr u32 PointShare = 2;

// The stubs and their constants.
constexpr size_t StubBytes = 320;

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    const auto code = [module_base](VAddr address) { return Hooks::Code(module_base, address); };
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the water splashes' hooks");
        return;
    }
    Xbyak::Label splash_rate;
    Xbyak::Label one;
    Xbyak::Label half;
    // A frame adds its length in 30 fps frames to the point's share, at most 1. A share of half or
    // more makes a splash and loses 1, so at 30 fps every frame makes one.
    const auto stub = [&](const Xbyak::Address& share, VAddr splash, VAddr next) {
        const void* start = c.getCurr();
        Xbyak::Label hold;
        c.test(rdi, rdi);
        c.jz(code(next));
        c.mov(rax, reinterpret_cast<u64>(g_shares.data()));
        c.vmovss(xmm0, dword[rip + code(StepTime)]);
        c.vmulss(xmm0, xmm0, dword[rip + splash_rate]);
        c.vaddss(xmm0, xmm0, share);
        c.vminss(xmm0, xmm0, dword[rip + one]);
        c.vucomiss(xmm0, dword[rip + half]);
        c.jb(hold, Xbyak::CodeGenerator::T_NEAR);
        c.vsubss(xmm0, xmm0, dword[rip + one]);
        c.vmovss(share, xmm0);
        c.jmp(code(splash));
        c.L(hold);
        c.vmovss(share, xmm0);
        c.jmp(code(next));
        return start;
    };
    const void* feet = stub(dword[rax + r13 * 4], FeetSplash, FeetNext);
    // The point's first frame in the water is always a fast one, as the game takes its way from the
    // feet to it for a frame's. That is all of a short dip off 30 fps, so it makes its splash.
    const void* point = c.getCurr();
    c.test(rdi, rdi);
    c.jz(code(PointNext));
    c.cmp(byte[rbp - PointWasIn], 0);
    c.je(code(PointSplash));
    stub(dword[rax + PointShare * 4], PointSplash, PointNext);
    c.L(splash_rate);
    c.dd(std::bit_cast<u32>(SplashRate));
    c.L(one);
    c.dd(std::bit_cast<u32>(1.0f));
    c.L(half);
    c.dd(std::bit_cast<u32>(0.5f));
    bool hooked = Hooks::Replace(module_base, Feet, c, capacity, feet) == Hooks::Result::Hooked;
    hooked &= Hooks::Replace(module_base, Point, c, capacity, point) == Hooks::Result::Hooked;

    if (Settings::Get().game.frame_rate != 30) {
        const void* crossing = c.getCurr();
        Xbyak::Label weigh;
        c.mov(rcx, ptr[r12 + States]);
        c.cmp(dword[rcx + State], Landing);
        c.jne(weigh);
        c.vinsertps(xmm0, xmm0, dword[r12 + FallSpeed], 0x10);
        c.L(weigh);
        c.vmulps(xmm0, xmm0, ptr[rip + code(CrossingWeights)]);
        c.jmp(code(CrossingNext));
        hooked &=
            Hooks::Replace(module_base, Crossing, c, capacity, crossing) == Hooks::Result::Hooked;
    }
    if (!hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: Kat's water splashes are not the expected code");
    }
}

} // namespace Gr2Port::WaterSplashes
