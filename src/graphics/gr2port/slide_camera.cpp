// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <cmath>
#include <cstring>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/slide_camera.h"

namespace Gr2Port::SlideCamera {

namespace {

// FUN_0156b180, the slide's camera: each of these instructions fills a vector register with the
// fraction of the way that a part of the camera moves this frame.
struct Move {
    Hooks::Entry entry;
    int fraction;
};
constexpr std::array Moves{
    // The point it looks at: vbroadcastss xmm3, [rax].
    Move{{0x156b3b7, 5, {0xc4, 0xe2, 0x79, 0x18, 0x18}}, 3},
    // Its up direction in a quick turn: vbroadcastss xmm13, [rbx + 0x180].
    Move{{0x156b3f7, 9, {0xc4, 0x62, 0x79, 0x18, 0xab, 0x80, 0x01, 0x00, 0x00}}, 13},
    // Its up direction otherwise: vpermilps xmm13, xmm1, 0.
    Move{{0x156b715, 6, {0xc4, 0x63, 0x79, 0x04, 0xe9, 0x00}}, 13},
    // Its turn to behind Kat: vbroadcastss xmm4, [rax].
    Move{{0x156c063, 5, {0xc4, 0xe2, 0x79, 0x18, 0x20}}, 4},
    // Its own place: vbroadcastss xmm2, [rax].
    Move{{0x156c465, 5, {0xc4, 0xe2, 0x79, 0x18, 0x10}}, 2},
};

// FUN_008b3860, the slide's update: vmulss xmm0, xmm0, [0.9]; vmulss xmm1, xmm1, [0.1] keep 0.9 of
// the camera's tilt and take 0.1 of the right stick's. The fps patches hold both for this frame.
constexpr Hooks::Entry Tilt{0x8b6593, 8, {0xc5, 0xfa, 0x59, 0x05, 0x39, 0x14, 0x00, 0x01}};
constexpr VAddr TiltNext = 0x8b65a3;
constexpr VAddr TiltKept = 0x1f7c740;
constexpr VAddr TiltTaken = 0x1f7c780;

// FUN_008c2900, the slide's turn: vmulss xmm0, xmm0, xmm8 makes what a turn adds to the camera's
// swing. It is the square of this frame's turn, so that of a whole 30 fps frame is it / f^2, with f
// this frame's time in 30 fps frames, and f of that is this frame's.
constexpr Hooks::Entry SwingAdded{0x8c3308, 5, {0xc4, 0xc1, 0x7a, 0x59, 0xc0}};
constexpr VAddr SwingAddedNext = SwingAdded.address + SwingAdded.size;

// vmulss xmm0, xmm0, [0.85] then keeps 0.85 of the swing. The fps patches hold that for this frame.
constexpr Hooks::Entry SwingFade{0x8c34fb, 8, {0xc5, 0xfa, 0x59, 0x05, 0x75, 0xcb, 0x5f, 0x01}};
constexpr VAddr SwingFadeNext = SwingFade.address + SwingFade.size;
constexpr VAddr SwingKept = 0x1f7c7e0;

// The stubs.
constexpr size_t StubBytes = 4096;

VAddr g_module_base = 0;

// This frame's share of the fraction of the way that a 30 fps frame moves.
float PS4_SYSV_ABI FrameFraction(float fraction) {
    float frames;
    std::memcpy(&frames, Hooks::Code(g_module_base, FrameShare), sizeof(frames));
    return 1.0f - std::pow(1.0f - fraction, frames);
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    g_module_base = module_base;
    const auto code = [module_base](VAddr address) { return Hooks::Code(module_base, address); };
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the slide camera's hooks");
        return;
    }
    bool hooked = true;
    const auto replace = [&](const Hooks::Entry& entry, const void* stub) {
        hooked &= Hooks::Replace(module_base, entry, c, capacity, stub) == Hooks::Result::Hooked;
    };

    for (const auto& [entry, fraction] : Moves) {
        const void* move = c.getCurr();
        c.db(entry.bytes.data(), entry.size);
        Hooks::SaveRegisters(c);
        c.vmovaps(xmm0, Xbyak::Xmm(fraction));
        c.mov(rax, reinterpret_cast<u64>(&FrameFraction));
        c.call(rax);
        c.vshufps(xmm0, xmm0, xmm0, 0);
        c.vmovdqu(ptr[rsp + fraction * Hooks::SavedVectorBytes], ymm0);
        Hooks::RestoreRegisters(c);
        c.jmp(code(entry.address + entry.size));
        replace(entry, move);
    }

    const void* tilt = c.getCurr();
    c.vmulss(xmm0, xmm0, dword[rip + code(TiltKept)]);
    c.vmulss(xmm1, xmm1, dword[rip + code(TiltTaken)]);
    c.jmp(code(TiltNext));
    replace(Tilt, tilt);

    const void* swing_added = c.getCurr();
    c.vmulss(xmm0, xmm0, xmm8);
    c.vdivss(xmm0, xmm0, dword[rip + code(FrameShare)]);
    c.jmp(code(SwingAddedNext));
    replace(SwingAdded, swing_added);

    const void* swing_fade = c.getCurr();
    c.vmulss(xmm0, xmm0, dword[rip + code(SwingKept)]);
    c.jmp(code(SwingFadeNext));
    replace(SwingFade, swing_fade);

    if (!hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the slide camera's steps are not the expected code");
    }
}

} // namespace Gr2Port::SlideCamera
