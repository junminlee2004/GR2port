// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <numbers>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/hair_flutter.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/strand_step.h"

namespace Gr2Port::HairFlutter {

namespace {

// FUN_01501b20, with the air's mean speed along the chain in xmm0: vsubss xmm1, xmm0,
// [rbx + 0xa8] subtracts the chain's limit, the speed in a frame above which the hair flutters.
constexpr Hooks::Entry Limit{0x1501f08, 8, {0xc5, 0xfa, 0x5c, 0x8b, 0xa8, 0x00, 0x00, 0x00}};
constexpr VAddr LimitNext = Limit.address + Limit.size;

// FUN_01501b20, with the excess in xmm1 and the chain in rbx: vmulss xmm1, xmm1, [0x18c5804]
// multiplies the excess by 0.4 into the size of the wave's push on the middle node.
constexpr Hooks::Entry Size{0x1502307, 8, {0xc5, 0xf2, 0x59, 0x0d, 0xf5, 0x34, 0x3c, 0x00}};
constexpr VAddr SizeNext = Size.address + Size.size;
constexpr float SizeFactor = 0.4f;

// The chain: its node count, its nodes' drags, its wave's rate and its limit. A step advances the
// wave's phase by the excess times PhaseFactor times the rate, in cycles.
constexpr u32 ChainNodes = 0x40;
constexpr u32 ChainDrags = 0x80;
constexpr u32 ChainRate = 0xb0;
constexpr u32 ChainLimit = 0xa8;
constexpr float PhaseFactor = 0.8333334f;

// FUN_01590f20, while Kat floats: vmovss xmm0, [0x18c6904] loads 0.045, the air that
// FUN_01523db0 then pushes along her hair in each frame.
constexpr Hooks::Entry FloatPush{0x15931d8, 8, {0xc5, 0xfa, 0x10, 0x05, 0x24, 0x37, 0x33, 0x00}};
constexpr VAddr FloatPushNext = FloatPush.address + FloatPush.size;
constexpr VAddr FloatPushAmount = 0x18c6904;

// FUN_008f6430, while Kat + 0x5464 is set and Kat + 0x5400 is 0: vaddps xmm0, xmm0, [rax + 0x70];
// vmovaps [rax + 0x70], xmm0 adds a swirl of air in xmm0, whose phase the fps patch turns by the
// frame's time, to the pushes of Kat's hair's root in rax.
constexpr Hooks::Entry Swirl{
    0x8fadba, 10, {0xc5, 0xf8, 0x58, 0x40, 0x70, 0xc5, 0xf8, 0x29, 0x40, 0x70}};
constexpr VAddr SwirlNext = Swirl.address + Swirl.size;

// FUN_008f6430 next, with the root's pushes in xmm0: vaddps xmm0, xmm0, [0x1845cc0] adds
// (0, -0.03, 0, 0) in Jupiter style and vaddps xmm0, xmm0, [0x1845cd0] adds (0, 0.015, 0, 0) in
// Lunar style, in each frame. xmm1 is written before it is read.
constexpr Hooks::Entry JupiterPush{0x8faeef, 8, {0xc5, 0xf8, 0x58, 0x05, 0xc9, 0xad, 0xf4, 0x00}};
constexpr VAddr JupiterPushNext = JupiterPush.address + JupiterPush.size;
constexpr VAddr JupiterPushAmount = 0x1845cc0;
constexpr Hooks::Entry LunarPush{0x8faf6f, 8, {0xc5, 0xf8, 0x58, 0x05, 0x59, 0xad, 0xf4, 0x00}};
constexpr VAddr LunarPushNext = LunarPush.address + LunarPush.size;
constexpr VAddr LunarPushAmount = 0x1845cd0;

// FUN_008f6430 next, while objects are in Kat's stasis field, with her hair's root in rax:
// vaddps xmm0, xmm0, [rax + 0x70]; vmovaps [rax + 0x70], xmm0 adds her up axis times 0.03 and a
// share of the objects' motion in each frame. xmm1 is written before it is read.
constexpr Hooks::Entry FieldPush{
    0x8fb417, 10, {0xc5, 0xf8, 0x58, 0x40, 0x70, 0xc5, 0xf8, 0x29, 0x40, 0x70}};
constexpr VAddr FieldPushNext = FieldPush.address + FieldPush.size;

// FUN_008f6430 next, with the step's time in xmm0 and her style's gravity per second in xmm1:
// vpermilps xmm0, xmm0, 0 broadcasts the time, and the game stores the product as the gravity of
// Kat's hair's root. The game does not read the product again.
constexpr Hooks::Entry StyleGravity{0x8fbac2, 6, {0xc4, 0xe3, 0x79, 0x04, 0xc0, 0x00}};
constexpr VAddr StyleGravityNext = StyleGravity.address + StyleGravity.size;

// 1/30 in all four lanes.
constexpr VAddr FrameTime = 0x18a0c60;

// FUN_01506ac0, a root's update: vmovaps xmm0, [r14 + 0x50] loads the gravity that the root's
// chains add to their speeds in a step. Other characters' roots keep a constant for a 30 fps
// frame, so every root stores a 30 fps frame's gravity and this takes the step's share of it.
constexpr Hooks::Entry RootGravity{0x1506ae5, 6, {0xc4, 0xc1, 0x78, 0x28, 0x46, 0x50}};
constexpr VAddr RootGravityNext = RootGravity.address + RootGravity.size;

// FUN_01506ac0 next, for each of the root's two wind bones: vmulps xmm0, xmm0, [0x18a0c60] takes
// 1/30 of the bone's offset as the air that moves past the root in a 30 fps frame. The game adds
// it to the step's air in each step. xmm5 is written before it is read.
constexpr Hooks::Entry WindBone{0x1506c68, 8, {0xc5, 0xf8, 0x59, 0x05, 0xf0, 0x9f, 0x39, 0x00}};
constexpr VAddr WindBoneNext = WindBone.address + WindBone.size;
constexpr Hooks::Entry SecondWindBone{
    0x1506cf2, 8, {0xc5, 0xf8, 0x59, 0x05, 0x66, 0x9f, 0x39, 0x00}};
constexpr VAddr SecondWindBoneNext = SecondWindBone.address + SecondWindBone.size;

// The frames per second the limit and the pushes are made for.
constexpr float GameRate = 30.0f;

// The stack bytes a stub moves down by first: the red zone.
constexpr s32 RedZone = 128;

// The thirteen stubs, their constant and the strand step's trampoline.
constexpr size_t StubBytes = 960;

VAddr g_module_base = 0;

// A node keeps 1 - drag of its speed in each step, gains the step's push and moves by its speed.
// For a push that turns by omega in each step, the node's swing is 1 / Response(drag, omega)
// times the push.
float Response(float drag, float omega) {
    const float keep = 1.0f - drag;
    const float cosine = std::cos(omega);
    return std::sqrt((1.0f - 2.0f * keep * cosine + keep * keep) * (1.0f - cosine));
}

float StepFrames() {
    float step;
    std::memcpy(&step, Hooks::Code(g_module_base, StepTime), sizeof(step));
    return step * GameRate;
}

// The size of the wave's push on chain's middle node for an excess. Steps shorter than a 30 fps
// frame follow the wave more closely, so the push takes the ratio of a 30 fps step's swing to this
// step's, at most 1, for the wave's turn in a 30 fps frame and the middle node's drag.
float PS4_SYSV_ABI FlutterSize(float excess, const u8* chain) {
    const float size = excess * SizeFactor;
    const float frames = StepFrames();
    if (!(frames > 0.0f) || frames >= 1.0f || !(excess > 0.0f)) {
        return size;
    }
    s32 nodes;
    const u8* drags;
    float rate;
    float drag;
    std::memcpy(&nodes, chain + ChainNodes, sizeof(nodes));
    std::memcpy(&drags, chain + ChainDrags, sizeof(drags));
    std::memcpy(&rate, chain + ChainRate, sizeof(rate));
    std::memcpy(&drag, drags + ((nodes + 1) >> 1) * sizeof(drag), sizeof(drag));
    const float turn = 2.0f * std::numbers::pi_v<float> * excess * PhaseFactor * rate / frames;
    const float ratio = Response(drag, turn * frames) / (frames * Response(drag, turn));
    return ratio < 1.0f ? size * ratio : size;
}

// Writes a stub that sets the low lane of xmm1 to FlutterSize of it and of the chain in rbx, and
// jumps to next. It keeps the flags and every other register.
const void* SizeStub(Xbyak::CodeGenerator& c, const u8* next) {
    using namespace Xbyak::util;
    const void* stub = c.getCurr();
    Hooks::SaveRegisters(c);
    c.vmovaps(xmm0, xmm1);
    c.mov(rdi, rbx);
    c.mov(rax, reinterpret_cast<u64>(&FlutterSize));
    c.call(rax);
    c.vmovss(dword[rsp + 1 * Hooks::SavedVectorBytes], xmm0);
    Hooks::RestoreRegisters(c);
    c.jmp(next);
    return stub;
}

} // namespace

bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    g_module_base = module_base;
    const auto code = [module_base](VAddr address) { return Hooks::Code(module_base, address); };
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the hair's hook");
        return false;
    }
    Xbyak::Label game_rate;
    const void* limit = c.getCurr();
    c.vmovss(xmm1, dword[rbx + ChainLimit]);
    c.vmulss(xmm1, xmm1, dword[rip + code(StepTime)]);
    c.vmulss(xmm1, xmm1, dword[rip + game_rate]);
    c.vsubss(xmm1, xmm0, xmm1);
    c.jmp(code(LimitNext));
    const void* size = SizeStub(c, code(SizeNext));
    const void* push = c.getCurr();
    c.vmovss(xmm0, dword[rip + code(FloatPushAmount)]);
    c.vmulss(xmm0, xmm0, dword[rip + code(StepTime)]);
    c.vmulss(xmm0, xmm0, dword[rip + game_rate]);
    c.jmp(code(FloatPushNext));
    const void* swirl = c.getCurr();
    c.lea(rsp, ptr[rsp - RedZone - 16]);
    c.vmovups(ptr[rsp], xmm1);
    c.vbroadcastss(xmm1, dword[rip + code(StepTime)]);
    c.vmulps(xmm0, xmm0, xmm1);
    c.vbroadcastss(xmm1, dword[rip + game_rate]);
    c.vmulps(xmm0, xmm0, xmm1);
    c.vmovups(xmm1, ptr[rsp]);
    c.lea(rsp, ptr[rsp + RedZone + 16]);
    c.vaddps(xmm0, xmm0, xword[rax + 0x70]);
    c.vmovaps(xword[rax + 0x70], xmm0);
    c.jmp(code(SwirlNext));
    const auto style_push = [&](VAddr amount, VAddr next) {
        const void* stub = c.getCurr();
        c.vmovss(xmm1, dword[rip + code(StepTime)]);
        c.vmulss(xmm1, xmm1, dword[rip + game_rate]);
        c.vshufps(xmm1, xmm1, xmm1, 0);
        c.vmulps(xmm1, xmm1, xword[rip + code(amount)]);
        c.vaddps(xmm0, xmm0, xmm1);
        c.jmp(code(next));
        return stub;
    };
    const void* jupiter = style_push(JupiterPushAmount, JupiterPushNext);
    const void* lunar = style_push(LunarPushAmount, LunarPushNext);
    const void* field = c.getCurr();
    c.vbroadcastss(xmm1, dword[rip + code(StepTime)]);
    c.vmulps(xmm0, xmm0, xmm1);
    c.vbroadcastss(xmm1, dword[rip + game_rate]);
    c.vmulps(xmm0, xmm0, xmm1);
    c.vaddps(xmm0, xmm0, xword[rax + 0x70]);
    c.vmovaps(xword[rax + 0x70], xmm0);
    c.jmp(code(FieldPushNext));
    const void* style_gravity = c.getCurr();
    c.vbroadcastss(xmm0, dword[rip + code(FrameTime)]);
    c.jmp(code(StyleGravityNext));
    const void* root_gravity = c.getCurr();
    c.vmovss(xmm0, dword[rip + code(StepTime)]);
    c.vmulss(xmm0, xmm0, dword[rip + game_rate]);
    c.vshufps(xmm0, xmm0, xmm0, 0);
    c.vmulps(xmm0, xmm0, xword[r14 + 0x50]);
    c.jmp(code(RootGravityNext));
    const auto wind_bone_air = [&](VAddr next) {
        const void* stub = c.getCurr();
        c.vbroadcastss(xmm5, dword[rip + code(StepTime)]);
        c.vmulps(xmm0, xmm0, xmm5);
        c.jmp(code(next));
        return stub;
    };
    const void* wind_bone = wind_bone_air(WindBoneNext);
    const void* second_wind_bone = wind_bone_air(SecondWindBoneNext);
    const StrandStep::Stubs strand_stubs = StrandStep::WriteStubs(module_base, c);
    c.L(game_rate);
    c.dd(std::bit_cast<u32>(GameRate));
    if (Hooks::Replace(module_base, Limit, c, capacity, limit) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the hair's step is not the expected code");
        return false;
    }
    if (Hooks::Replace(module_base, Size, c, capacity, size) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the hair's flutter is not the expected code");
        return false;
    }
    if (Hooks::Replace(module_base, FloatPush, c, capacity, push) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the float's push on the hair is not the expected code");
        return false;
    }
    if (Hooks::Replace(module_base, Swirl, c, capacity, swirl) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: Kat's swirl on the hair is not the expected code");
        return false;
    }
    if (Hooks::Replace(module_base, JupiterPush, c, capacity, jupiter) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, LunarPush, c, capacity, lunar) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the styles' push on the hair is not the expected code");
        return false;
    }
    if (Hooks::Replace(module_base, FieldPush, c, capacity, field) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the field's push on the hair is not the expected code");
        return false;
    }
    if (Hooks::Replace(module_base, StyleGravity, c, capacity, style_gravity) !=
            Hooks::Result::Hooked ||
        Hooks::Replace(module_base, RootGravity, c, capacity, root_gravity) !=
            Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the hair's gravity is not the expected code");
        return false;
    }
    if (Hooks::Replace(module_base, WindBone, c, capacity, wind_bone) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, SecondWindBone, c, capacity, second_wind_bone) !=
            Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the wind bones' air is not the expected code");
        return false;
    }
    return StrandStep::Install(module_base, c, capacity, strand_stubs);
}

} // namespace Gr2Port::HairFlutter
