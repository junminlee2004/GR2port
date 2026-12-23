// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <bit>
#include <cstring>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/camera_follow.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/hooks.h"

namespace Gr2Port::CameraFollow {

namespace {

// FUN_009148e0 gives all cameras Kat's place before she moves in this frame, so they trail her by a
// frame: vmovaps [CameraTarget], xmm0. The game writes xmm1 and xmm2 before it reads them again.
constexpr Hooks::Entry Target{0x914936, 8, {0xc5, 0xf8, 0x29, 0x05, 0x92, 0xa9, 0x61, 0x01}};
constexpr VAddr CameraTarget = 0x1f2f2d0;
// Its first parameter: the frame's time, or 0 when the game puts her somewhere and cuts to there.
constexpr int FrameTimeAt = -0xb0;

// The cameras look ahead by a number of frames of her speed, which makes up for a part of what they
// trail her by. Each instruction loads the frame's time for that: vmovss reg, [StepTime].
struct Lead {
    Hooks::Entry entry;
    int time;
};
constexpr std::array Leads{
    // FUN_01562700, the camera in the air.
    Lead{{0x1565342, 8, {0xc5, 0xfa, 0x10, 0x3d, 0xba, 0x5d, 0x99, 0x00}}, 7},
    // FUN_01567bd0, the camera on foot.
    Lead{{0x156a03b, 8, {0xc5, 0xfa, 0x10, 0x25, 0xc1, 0x10, 0x99, 0x00}}, 4},
    // FUN_0156dce0, the camera of a Special Attack's flight.
    Lead{{0x156f51e, 8, {0xc5, 0xfa, 0x10, 0x3d, 0xde, 0xbb, 0x98, 0x00}}, 7},
};
constexpr float LeadFrame = 1.0f / 30.0f;

// The points the cameras look at. A step is the part of the way in xmm2 times the way, in xmm1,
// and the camera's drift at rax, which a kick or a landing sets: vaddps xmm0, xmm0, [rax];
// vaddps xmm0, xmm0, xmm1.
constexpr std::array Looks{
    // The camera in the air.
    Hooks::Entry{0x1565748, 8, {0xc5, 0xf8, 0x58, 0x00, 0xc5, 0xf8, 0x58, 0xc1}},
    // The camera of a Special Attack's flight.
    Hooks::Entry{0x156f923, 8, {0xc5, 0xf8, 0x58, 0x00, 0xc5, 0xf8, 0x58, 0xc1}},
};
constexpr int LookPart = 2;
constexpr int LookStep = 1;

// The camera on foot: vmulps xmm1, xmm2, xmm1; mov rdi, r15. The part is still in xmm10, and in
// xmm2 is the fps patches' share of it, with which the camera trails her further at high frame
// rates.
constexpr Hooks::Entry FootLook{0x156a54c, 7, {0xc5, 0xe8, 0x59, 0xc9, 0x4c, 0x89, 0xff}};
constexpr int FootLookPart = 10;

// The cameras' eyes. Each instruction fills a vector register with the part of the way that the
// eye goes.
struct Eye {
    Hooks::Entry entry;
    int part;
};
constexpr std::array Eyes{
    // The camera in the air: vpermilps xmm0, xmm3, 0.
    Eye{{0x156592e, 6, {0xc4, 0xe3, 0x79, 0x04, 0xc3, 0x00}}, 0},
    // The camera on foot: vpermilps xmm0, xmm0, 0.
    Eye{{0x156a66e, 6, {0xc4, 0xe3, 0x79, 0x04, 0xc0, 0x00}}, 0},
    // The camera of a Special Attack's flight: vpermilps xmm0, xmm5, 0.
    Eye{{0x156fb0f, 6, {0xc4, 0xe3, 0x79, 0x04, 0xc5, 0x00}}, 0},
};

// The stubs.
constexpr size_t StubBytes = 3584;

VAddr g_module_base = 0;

// This frame's share of a 30 fps frame's step. With it a camera that goes this part of the way
// trails a steady move by the same distance as at 30 fps.
float PS4_SYSV_ABI StepShare(float part) {
    float frames;
    std::memcpy(&frames, Hooks::Code(g_module_base, FrameShare), sizeof(frames));
    return frames / (1.0f - part + part * frames);
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    g_module_base = module_base;
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the hooks of the cameras that follow Kat");
        return;
    }
    bool hooked = true;
    const auto replace = [&](const Hooks::Entry& entry, const void* stub) {
        c.jmp(Hooks::Code(module_base, entry.address + entry.size));
        hooked &= Hooks::Replace(module_base, entry, c, capacity, stub) == Hooks::Result::Hooked;
    };
    // Between SaveRegisters and RestoreRegisters: scales a saved vector register to this frame's
    // share, by the part of the way in another.
    const auto share = [&](int step, int part) {
        const Xbyak::Address saved = ptr[rsp + step * Hooks::SavedVectorBytes];
        c.vmovss(xmm0, dword[rsp + part * Hooks::SavedVectorBytes]);
        c.mov(rax, reinterpret_cast<u64>(&StepShare));
        c.call(rax);
        c.vshufps(xmm0, xmm0, xmm0, 0);
        c.vmulps(xmm0, xmm0, saved);
        c.vmovaps(saved, xmm0);
    };

    // The target goes this frame's share of the way to her, which leaves it a 30 fps frame behind.
    Xbyak::Label cut, whole, lead_frame;
    const void* target = c.getCurr();
    c.cmp(dword[rbp + FrameTimeAt], 0);
    c.je(cut);
    c.vmovaps(xmm1, ptr[rip + Hooks::Code(module_base, CameraTarget)]);
    c.vsubps(xmm0, xmm0, xmm1);
    c.vmovss(xmm2, dword[rip + whole]);
    c.vminss(xmm2, xmm2, dword[rip + Hooks::Code(module_base, FrameShare)]);
    c.vshufps(xmm2, xmm2, xmm2, 0);
    c.vmulps(xmm0, xmm0, xmm2);
    c.vaddps(xmm0, xmm0, xmm1);
    c.L(cut);
    c.vmovaps(ptr[rip + Hooks::Code(module_base, CameraTarget)], xmm0);
    replace(Target, target);
    c.L(whole);
    c.dd(std::bit_cast<u32>(1.0f));

    for (const auto& [entry, time] : Leads) {
        const void* lead = c.getCurr();
        c.vmovss(Xbyak::Xmm(time), dword[rip + lead_frame]);
        replace(entry, lead);
    }
    c.L(lead_frame);
    c.dd(std::bit_cast<u32>(LeadFrame));

    for (const Hooks::Entry& entry : Looks) {
        const void* look = c.getCurr();
        c.vaddps(Xbyak::Xmm(LookStep), Xbyak::Xmm(LookStep), ptr[rax]);
        Hooks::SaveRegisters(c);
        share(LookStep, LookPart);
        Hooks::RestoreRegisters(c);
        c.vaddps(xmm0, xmm0, Xbyak::Xmm(LookStep));
        replace(entry, look);
    }

    const void* foot_look = c.getCurr();
    c.vshufps(xmm2, Xbyak::Xmm(FootLookPart), Xbyak::Xmm(FootLookPart), 0);
    c.vmulps(Xbyak::Xmm(LookStep), xmm2, Xbyak::Xmm(LookStep));
    Hooks::SaveRegisters(c);
    share(LookStep, FootLookPart);
    Hooks::RestoreRegisters(c);
    c.mov(rdi, r15);
    replace(FootLook, foot_look);

    for (const auto& [entry, part] : Eyes) {
        const void* eye = c.getCurr();
        c.db(entry.bytes.data(), entry.size);
        Hooks::SaveRegisters(c);
        share(part, part);
        Hooks::RestoreRegisters(c);
        replace(entry, eye);
    }
    if (!hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the cameras that follow Kat are not the expected code");
    }
}

} // namespace Gr2Port::CameraFollow
