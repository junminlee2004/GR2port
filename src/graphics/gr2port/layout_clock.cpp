// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <bit>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/game_memory.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/layout_clock.h"

namespace Gr2Port::LayoutClock {

namespace {

// FUN_013e4a90, which steps a layout animation, with the step in ticks in xmm1:
// vaddss xmm1, xmm1, [0.5] rounds it before vcvttss2si eax, xmm1 takes the whole ticks.
constexpr Hooks::Entry StepRounding{0x13e5700, 8, {0xc5, 0xf2, 0x58, 0x0d, 0x54, 0xf6, 0x4d, 0x00}};
constexpr VAddr StepRoundingNext = StepRounding.address + StepRounding.size;

// FUN_01773340 starts a comic page's caption with a speed in seconds a 30 fps frame: 1/30, or -1/6
// to play it back. The fps patch loads the frame's time instead, or calls its own code for -5 times
// it, but an animation's step already takes the frame's share of a 30 fps frame.
constexpr Hooks::Entry CaptionSpeed{0x1773471, 8, {0xc5, 0xfa, 0x10, 0x05, 0x9f, 0x91, 0x80, 0x00}};
constexpr VAddr CaptionSpeedNext = CaptionSpeed.address + CaptionSpeed.size;
constexpr Hooks::Entry CaptionBackSpeed{
    0x17734b6, 8, {0xe8, 0x45, 0xca, 0x2e, 0x00, 0x0f, 0x1f, 0x00}};
constexpr VAddr CaptionBackSpeedNext = CaptionBackSpeed.address + CaptionBackSpeed.size;
// The game's two speeds, floats.
constexpr VAddr ForwardSpeed = 0x18c37b4;
constexpr VAddr BackSpeed = 0x18c37b8;

// FUN_013e4a90 samples a layout's clip at the clip's ticks. The fps patch's code there rounds the
// ticks down to a whole 30 fps frame for a clip in its table, so that a texture offset that jumps
// from picture to picture is never between two. The table holds the clips' addresses, and a clip
// without such a track can get into it. With the ticks in xmm0 the game goes on with the clip in
// rax, the clip's state in rbx, the skeleton in r14 and the layout's tracks at rbp - 0xe0.
constexpr Hooks::Entry ClipTicks{0x13e4b58, 5, {0xe8, 0xa3, 0x39, 0x0b, 0xff}};
constexpr VAddr ClipTicksNext = ClipTicks.address + ClipTicks.size;
constexpr VAddr PatchClipTicks = 0x498500;
constexpr u32 StateTicks = 0x20;
constexpr s32 LayoutTracks = -0xe0;

// A skeleton's float tracks: their count, and the distance from TrackNames to their name hashes.
constexpr u64 TrackCount = 0x12;
constexpr u64 TrackNames = 0x24;

// The layout's tracks are a std::map by name hash of records with the property a track moves.
constexpr u64 MapHead = 0x8;
constexpr u64 NodeLeft = 0x0;
constexpr u64 NodeParent = 0x8;
constexpr u64 NodeRight = 0x10;
constexpr u64 NodeIsNil = 0x19;
constexpr u64 NodeName = 0x20;
constexpr u64 NodeRecord = 0x28;
constexpr u64 RecordProperty = 0x14;
constexpr u32 TextureOffset = 0xb;

// The stubs and their constants.
constexpr size_t StubBytes = 160;

bool MovesTexture(u64 skeleton, u64 tracks) {
    const u64 names = skeleton + TrackNames + Load<u32>(skeleton + TrackNames);
    const u64 head = Load<u64>(tracks + MapHead);
    for (u32 i = 0; i < Load<u16>(skeleton + TrackCount); i++) {
        const u32 name = Load<u32>(names + i * sizeof(u32));
        u64 node = Load<u64>(head + NodeParent);
        while (Load<u8>(node + NodeIsNil) == 0 && Load<u32>(node + NodeName) != name) {
            node = Load<u64>(node + (Load<u32>(node + NodeName) < name ? NodeRight : NodeLeft));
        }
        if (Load<u8>(node + NodeIsNil) == 0 &&
            Load<u32>(Load<u64>(node + NodeRecord) + RecordProperty) == TextureOffset) {
            return true;
        }
    }
    return false;
}

// The patch's ticks for a clip that moves a texture offset, and the clip's own for any other.
float PS4_SYSV_ABI SampleTicks(float patch_ticks, float ticks, u64 skeleton, u64 tracks) {
    return MovesTexture(skeleton, tracks) ? patch_ticks : ticks;
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the layout clock's hook");
        return;
    }
    const auto code = [module_base](VAddr address) { return Hooks::Code(module_base, address); };
    Xbyak::Label whole_tick, one, half;

    // A step under one tick keeps the game's rounding.
    const void* stub = c.getCurr();
    c.vcomiss(xmm1, dword[rip + one]);
    c.jae(whole_tick);
    c.vaddss(xmm1, xmm1, dword[rip + half]);
    c.jmp(code(StepRoundingNext));
    // FramePhase moves on by the real frame's time once per game frame.
    c.L(whole_tick);
    c.vaddss(xmm1, xmm1, dword[rip + code(FramePhase)]);
    c.jmp(code(StepRoundingNext));
    c.L(one);
    c.dd(std::bit_cast<u32>(1.0f));
    c.L(half);
    c.dd(std::bit_cast<u32>(0.5f));
    if (Hooks::Replace(module_base, StepRounding, c, capacity, stub) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the layout clock's rounding is not the expected code");
        return;
    }

    // The caption takes the game's speeds, so its step is the frame's time once.
    const void* forward = c.getCurr();
    c.vmovss(xmm0, dword[rip + code(ForwardSpeed)]);
    c.jmp(code(CaptionSpeedNext));
    const void* back = c.getCurr();
    c.vmovss(xmm0, dword[rip + code(BackSpeed)]);
    c.jmp(code(CaptionBackSpeedNext));
    if (Hooks::Replace(module_base, CaptionSpeed, c, capacity, forward) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, CaptionBackSpeed, c, capacity, back) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the comic caption's speeds are not the expected code");
    }

    Xbyak::Label sample;
    const void* ticks = c.getCurr();
    c.call(code(PatchClipTicks));
    c.vcvtsi2ss(xmm1, xmm1, dword[rbx + StateTicks]);
    c.vucomiss(xmm0, xmm1);
    c.je(sample);
    c.push(rax);
    c.push(rax);
    c.mov(rdi, r14);
    c.mov(rsi, qword[rbp + LayoutTracks]);
    c.mov(rax, reinterpret_cast<u64>(&SampleTicks));
    c.call(rax);
    c.pop(rax);
    c.pop(rax);
    c.L(sample);
    c.jmp(code(ClipTicksNext));
    if (Hooks::Replace(module_base, ClipTicks, c, capacity, ticks) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: a layout clip's ticks are not the expected code");
    }
}

} // namespace Gr2Port::LayoutClock
