// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/kat_steps.h"

namespace Gr2Port::KatSteps {

namespace {

enum class Kind {
    // The part of a value that is left after a frame.
    Kept,
    // What a frame adds to a value.
    Added,
    // The part of a value, or of the way to its goal, that a frame takes.
    Taken,
    // A random push that a frame gives, with the frame's time in it already. Such pushes add up
    // with the square root of their number.
    RandomPush,
};

// Each of these instructions fills a vector register with a step of one frame.
struct Step {
    Hooks::Entry entry;
    int step;
    Kind kind;
};
constexpr std::array Steps{
    // FUN_00901720: something that moves pushed Kat. The part of her speed from it that is left:
    // vbroadcastss xmm2, [rbx].
    Step{{0x906cd8, 5, {0xc4, 0xe2, 0x79, 0x18, 0x13}}, 2, Kind::Kept},
    // The angle it turns her by, before the speed of that turn: vmovss xmm0, [rbx + 0xc].
    Step{{0x906d00, 5, {0xc5, 0xfa, 0x10, 0x43, 0x0c}}, 0, Kind::Added},
    // FUN_008b3860, the slide: its two side effects fade in with her speed: vmovss xmm0,
    // [r14 + 0x4c20].
    Step{{0x8b66e2, 9, {0xc4, 0xc1, 0x7a, 0x10, 0x86, 0x20, 0x4c, 0x00, 0x00}}, 0, Kind::Added},
    // Her speed to the side moves strength from one to the other: vaddps xmm3, xmm4, xmm3;
    // test rcx, rcx; vaddps xmm0, xmm3, xmm0.
    Step{{0x8b6752, 11, {0xc5, 0xd8, 0x58, 0xdb, 0x48, 0x85, 0xc9, 0xc5, 0xe0, 0x58, 0xc0}},
         0,
         Kind::Added},
    // FUN_0088d180, the start of the Lunar Style kick: her speed grows toward its target:
    // vmulps xmm0, xmm0, [r15 + 0xc0].
    Step{{0x88d1bd, 9, {0xc4, 0xc1, 0x78, 0x59, 0x87, 0xc0, 0x00, 0x00, 0x00}}, 0, Kind::Added},
    // FUN_00891790, after that kick bounced off: the part of her speed that a frame takes:
    // vbroadcastss xmm1, [r14 + 0x298].
    Step{{0x8917dd, 9, {0xc4, 0xc2, 0x79, 0x18, 0x8e, 0x98, 0x02, 0x00, 0x00}}, 1, Kind::Taken},
    // FUN_00872b60, the Quake Stomp: what she hits pushes her off, back and up:
    // vbroadcastss xmm0, [rax + 0x320] and vbroadcastss xmm2, [rax + 0x324].
    Step{{0x8734f6, 9, {0xc4, 0xe2, 0x79, 0x18, 0x80, 0x20, 0x03, 0x00, 0x00}}, 0, Kind::Added},
    Step{{0x8734ff, 9, {0xc4, 0xe2, 0x79, 0x18, 0x90, 0x24, 0x03, 0x00, 0x00}}, 2, Kind::Added},
    // FUN_008af9d0, the slide in the Lunar Style: the ground pulls Kat upright against the lean the
    // left stick gives her: vbroadcastss xmm12, [rcx + rax * 4].
    Step{{0x8b0625, 6, {0xc4, 0x62, 0x79, 0x18, 0x24, 0x81}}, 12, Kind::Taken},
    // FUN_008e1b80, Kat's scarf: her speed sways it, by a random push each frame:
    // vmulss xmm2, xmm2, xmm8.
    Step{{0x8e8db5, 5, {0xc4, 0xc1, 0x6a, 0x59, 0xd0}}, 2, Kind::RandomPush},
    // FUN_0088cbd0, the Lunar Style kick: the point she aims at follows the target:
    // vbroadcastss xmm2, [rcx + rax * 4].
    Step{{0x88cd26, 6, {0xc4, 0xe2, 0x79, 0x18, 0x14, 0x81}}, 2, Kind::Taken},
    // FUN_00d24320, a partner such as Raven coasts after a move, as after her rise before a kick:
    // the part of the speed that a frame takes, vmovss xmm0, [rdi + 0x20]. Its share in proportion
    // to the frame's time keeps the way she coasts the same.
    Step{{0xd24320, 5, {0xc5, 0xfa, 0x10, 0x47, 0x20}}, 0, Kind::Added},
    // FUN_00cb1310, FUN_00cb2470, FUN_00cbbc00 and FUN_01126190, a partner's kicks: the part of the
    // way that a frame turns the kick toward its target: vmovss xmm0, [r13 + 0x20],
    // [r12 + 0x20], [rbx + 0x20] and [r12 + 0x20].
    Step{{0xcb1aa1, 6, {0xc4, 0xc1, 0x7a, 0x10, 0x45, 0x20}}, 0, Kind::Taken},
    Step{{0xcb289f, 7, {0xc4, 0xc1, 0x7a, 0x10, 0x44, 0x24, 0x20}}, 0, Kind::Taken},
    Step{{0xcbbecf, 5, {0xc5, 0xfa, 0x10, 0x43, 0x20}}, 0, Kind::Taken},
    Step{{0x11265bf, 7, {0xc4, 0xc1, 0x7a, 0x10, 0x44, 0x24, 0x20}}, 0, Kind::Taken},
    // FUN_00c72e40, a partner's kick beside Kat: the part of a push that moves her in a frame:
    // vbroadcastss xmm1, [rcx + rax * 4].
    Step{{0xc73781, 6, {0xc4, 0xe2, 0x79, 0x18, 0x0c, 0x81}}, 1, Kind::Added},
};

// These load a step of one frame from a constant, into xmm0.
struct ConstantStep {
    Hooks::Entry entry;
    VAddr constant;
    Kind kind;
};
constexpr std::array ConstantSteps{
    // FUN_015ab9b0, the landing with the left stick held and no jump allowed yet:
    // vmovss xmm0, [0.9].
    ConstantStep{
        {0x15aca52, 8, {0xc5, 0xfa, 0x10, 0x05, 0x5e, 0xa3, 0x31, 0x00}}, 0x18c6db8, Kind::Kept},
    // FUN_008e1b80, Kat's scarf: how much each of its two ends moves with her goes to a new random
    // value: vmovss xmm0, [0.3].
    ConstantStep{
        {0x8e9e2b, 8, {0xc5, 0xfa, 0x10, 0x05, 0x11, 0xe3, 0xfc, 0x00}}, 0x18b8144, Kind::Taken},
};
// The landing again, with a part that depends on where the stick points: vminss xmm0, xmm0, [0.98].
constexpr ConstantStep LandingKeptAtMost{
    {0x15ac9f4, 8, {0xc5, 0xfa, 0x5d, 0x05, 0xc8, 0xa3, 0x31, 0x00}}, 0x18c6dc4, Kind::Kept};

// These multiply xmm0 by a step of one frame from a constant. The game writes scratch before it
// reads it again.
struct ConstantFactor {
    ConstantStep step;
    int scratch;
};
constexpr std::array ConstantFactors{
    // FUN_01585990, the stasis field: what pushes her fades: vmulps xmm0, xmm0, [0.9].
    ConstantFactor{
        {{0x1585e5a, 8, {0xc5, 0xf8, 0x59, 0x05, 0xbe, 0xff, 0x31, 0x00}}, 0x18a5e20, Kind::Kept},
        1},
    // FUN_00901720: Kat's speech balloon goes to its place beside her: vmulps xmm0, xmm0, [0.15].
    ConstantFactor{
        {{0x901844, 8, {0xc5, 0xf8, 0x59, 0x05, 0xf4, 0x47, 0xf4, 0x00}}, 0x1846040, Kind::Taken},
        3},
    // FUN_00c6e470, FUN_00c7b5a0 and FUN_00c72e40, a partner's kicks beside Kat: her speed, and in
    // the last the push, fade: vmulps xmm0, xmm0, [0.95], twice, and [0.9].
    ConstantFactor{
        {{0xc6f4dc, 8, {0xc5, 0xf8, 0x59, 0x05, 0xcc, 0x78, 0xbf, 0x00}}, 0x1866db0, Kind::Kept},
        1},
    ConstantFactor{
        {{0xc7c55f, 8, {0xc5, 0xf8, 0x59, 0x05, 0xb9, 0xb4, 0xbe, 0x00}}, 0x1867a20, Kind::Kept},
        1},
    ConstantFactor{
        {{0xc7378b, 8, {0xc5, 0xf8, 0x59, 0x05, 0xed, 0x3a, 0xbf, 0x00}}, 0x1867280, Kind::Kept},
        1},
};

// FUN_0159edc0, FUN_015bc640 and FUN_015c8ab0, Kat in the air against a wall too steep to stand on:
// she can jump off it until her speed into it, squared and added up each frame, reaches 1.
// vaddss reg, reg, [the sum] adds a frame's.
struct WallPress {
    Hooks::Entry entry;
    int speed;
};
constexpr std::array WallPresses{
    WallPress{{0x15a2e08, 10, {0xc4, 0xc1, 0x7a, 0x58, 0x84, 0x24, 0xa4, 0x58, 0x00, 0x00}}, 0},
    WallPress{{0x15c0e76, 8, {0xc5, 0xf2, 0x58, 0x8b, 0xa4, 0x58, 0x00, 0x00}}, 1},
    WallPress{{0x15cb608, 9, {0xc4, 0xc1, 0x72, 0x58, 0x8f, 0xa4, 0x58, 0x00, 0x00}}, 1},
};
// Away from the wall each frame takes 0.1 from the sum: vaddss xmm0, xmm0, [-0.1], with 0 in xmm1.
constexpr std::array WallRests{
    Hooks::Entry{0x15a2dde, 8, {0xc5, 0xfa, 0x58, 0x05, 0x16, 0x3e, 0x32, 0x00}},
    Hooks::Entry{0x15c0e5c, 8, {0xc5, 0xfa, 0x58, 0x05, 0x34, 0x62, 0x30, 0x00}},
    Hooks::Entry{0x15cac9e, 8, {0xc5, 0xfa, 0x58, 0x05, 0xda, 0xc5, 0x2f, 0x00}},
};
constexpr float WallRest = -0.1f;

// FUN_015c8ab0 again: a spring sways Kat's body when she lands there. Each frame keeps 0.93 of its
// speed and adds -0.4 times its offset: vmulss xmm0, xmm0, [0.93] and vmulss xmm1, xmm1, [-0.4].
constexpr Hooks::Entry SwayKept{0x15c9ad3, 8, {0xc5, 0xfa, 0x59, 0x05, 0x51, 0xd7, 0x2f, 0x00}};
constexpr VAddr SwayKeptPart = 0x18c722c;
constexpr Hooks::Entry SwayPull{0x15c9aed, 8, {0xc5, 0xf2, 0x59, 0x0d, 0x3b, 0xd7, 0x2f, 0x00}};
constexpr VAddr SwayPullPart = 0x18c7230;

// FUN_008ab8d0, the Lunar Style hop: vsubps xmm0, xmm0, [r14 + 0x54b0] pulls her down by 1 m/s each
// frame while the hop's timer runs.
constexpr Hooks::Entry HopFall{0x8abbe2, 9, {0xc4, 0xc1, 0x78, 0x5c, 0x86, 0xb0, 0x54, 0x00, 0x00}};
constexpr u32 Up = 0x54b0;

// FUN_00901720 again: vmulss xmm0, xmm0, [rbx + 4] keeps a part of the speed of that turn.
constexpr Hooks::Entry TurnKept{0x906e65, 5, {0xc5, 0xfa, 0x59, 0x43, 0x04}};

// FUN_00872b60, the Quake Stomp: vbroadcastss xmm0, [rax + 0x2fc] loads the part of the hop's speed
// that is left after a frame, 0.85, while the hop's timer runs. At 30 fps the last frame of the
// timer keeps all of it. ebx is the time left, in 1/75000 s.
constexpr Hooks::Entry HopKept{0x873431, 9, {0xc4, 0xe2, 0x79, 0x18, 0x80, 0xfc, 0x02, 0x00, 0x00}};
constexpr u32 WholeFrameTime = 2500;

// FUN_008ac3c0, the Lunar Style run: vbroadcastss xmm0, [the step's time] starts the way Kat falls
// in this frame. She is on the ground if that reaches it. In a high frame rate's frame it is
// shorter than her steps lift her, so she kept leaving the ground and landing in the crouch before
// a jump, and each landing takes most of her speed. The game writes xmm2 before it reads it again.
constexpr Hooks::Entry Fall{0x8ad730, 9, {0xc4, 0xe2, 0x79, 0x18, 0x05, 0xcb, 0xd9, 0x64, 0x01}};
// In the state at r12: 2 while she is in the air.
constexpr u32 LunarGround = 0xac;
constexpr u32 InAir = 2;

// FUN_00ce23d0, the push back and up after a partner's gravity kick lands, and nine more pushes of
// partners. The speed is the push's time by its strength, each frame takes a fixed part off the
// strength, and after a set time the last speed stays until the move ends.
struct Push {
    // cmp edx, [r14 + end]; jae held: edx is the push's time, in 1/75000 s.
    VAddr window;
    u8 end;
    VAddr held;
    // vsubss xmm0, xmm1, [r14 + part]
    VAddr loss;
    u8 part;
};
constexpr std::array Pushes{
    Push{0xc5dba4, 0x34, 0xc5dd6f, 0xc5dd5b, 0x24}, Push{0xc60914, 0x34, 0xc60adf, 0xc60acb, 0x24},
    Push{0xc61764, 0x34, 0xc6192f, 0xc6191b, 0x24}, Push{0xcc2208, 0x30, 0xcc2316, 0xcc2302, 0x20},
    Push{0xcca8f4, 0x34, 0xccaabf, 0xccaaab, 0x24}, Push{0xccb844, 0x34, 0xccba0f, 0xccb9fb, 0x24},
    Push{0xccd094, 0x34, 0xccd25f, 0xccd24b, 0x24}, Push{0xccf354, 0x34, 0xccf51f, 0xccf50b, 0x24},
    Push{0xcd14a4, 0x34, 0xcd166f, 0xcd165b, 0x24}, Push{0xce23e4, 0x34, 0xce24f3, 0xce24df, 0x24},
};
constexpr u8 WindowBytes = 10;

// The stubs.
constexpr size_t StubBytes = 16384;

VAddr g_module_base = 0;

float PS4_SYSV_ABI Kept(float part) {
    float frames;
    std::memcpy(&frames, Hooks::Code(g_module_base, FrameShare), sizeof(frames));
    return std::pow(part, frames);
}

float PS4_SYSV_ABI Taken(float part) {
    return 1.0f - Kept(1.0f - part);
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    g_module_base = module_base;
    const auto code = [module_base](VAddr address) { return Hooks::Code(module_base, address); };
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the hooks of Kat's moves");
        return;
    }
    bool hooked = true;
    const auto replace = [&](const Hooks::Entry& entry, const void* stub) {
        c.jmp(code(entry.address + entry.size));
        hooked &= Hooks::Replace(module_base, entry, c, capacity, stub) == Hooks::Result::Hooked;
    };
    // Between SaveRegisters and RestoreRegisters: scales the step in the saved vector register.
    const auto scale = [&](int step, Kind kind) {
        const Xbyak::Address saved = ptr[rsp + step * Hooks::SavedVectorBytes];
        c.vmovaps(xmm0, saved);
        if (kind == Kind::Added) {
            c.vbroadcastss(xmm1, dword[rip + code(FrameShare)]);
            c.vmulps(xmm0, xmm0, xmm1);
        } else if (kind == Kind::RandomPush) {
            c.vbroadcastss(xmm1, dword[rip + code(FrameShare)]);
            c.vsqrtps(xmm1, xmm1);
            c.vdivps(xmm0, xmm0, xmm1);
        } else {
            c.mov(rax, reinterpret_cast<u64>(kind == Kind::Kept ? &Kept : &Taken));
            c.call(rax);
            c.vshufps(xmm0, xmm0, xmm0, 0);
        }
        c.vmovaps(saved, xmm0);
    };

    for (const auto& [entry, step, kind] : Steps) {
        const void* stub = c.getCurr();
        c.db(entry.bytes.data(), entry.size);
        Hooks::SaveRegisters(c);
        scale(step, kind);
        Hooks::RestoreRegisters(c);
        replace(entry, stub);
    }

    // Multiplies xmm0 by the part that is left after this frame.
    const auto keep = [&](const Hooks::Entry& entry, const Xbyak::Address& part) {
        const void* stub = c.getCurr();
        Hooks::SaveRegisters(c);
        c.vmovss(xmm0, part);
        c.mov(rax, reinterpret_cast<u64>(&Kept));
        c.call(rax);
        c.vmulss(xmm0, xmm0, dword[rsp]);
        c.vmovaps(ptr[rsp], xmm0);
        Hooks::RestoreRegisters(c);
        replace(entry, stub);
    };
    keep(TurnKept, dword[rbx + 4]);
    keep(SwayKept, dword[rip + code(SwayKeptPart)]);

    const void* sway_pull = c.getCurr();
    c.vmulss(xmm1, xmm1, dword[rip + code(SwayPullPart)]);
    c.vmulss(xmm1, xmm1, dword[rip + code(FrameShare)]);
    replace(SwayPull, sway_pull);

    Xbyak::Label running, one;
    const void* hop_kept = c.getCurr();
    c.db(HopKept.bytes.data(), HopKept.size);
    Hooks::SaveRegisters(c);
    scale(0, Kind::Kept);
    Hooks::RestoreRegisters(c);
    c.cmp(ebx, WholeFrameTime);
    c.jae(running);
    c.vbroadcastss(xmm0, dword[rip + one]);
    c.L(running);
    replace(HopKept, hop_kept);
    c.L(one);
    c.dd(std::bit_cast<u32>(1.0f));

    // On the ground she falls for a whole 30 fps frame.
    Xbyak::Label in_air;
    const void* fall = c.getCurr();
    c.vbroadcastss(xmm0, dword[rip + code(StepTime)]);
    c.cmp(dword[r12 + LunarGround], InAir);
    c.je(in_air);
    c.vbroadcastss(xmm2, dword[rip + code(FrameShare)]);
    c.vdivps(xmm0, xmm0, xmm2);
    c.L(in_air);
    replace(Fall, fall);

    for (const auto& [entry, constant, kind] : ConstantSteps) {
        const void* stub = c.getCurr();
        c.vmovss(xmm0, dword[rip + code(constant)]);
        Hooks::SaveRegisters(c);
        scale(0, kind);
        Hooks::RestoreRegisters(c);
        replace(entry, stub);
    }

    const void* landing_kept_at_most = c.getCurr();
    c.vminss(xmm0, xmm0, dword[rip + code(LandingKeptAtMost.constant)]);
    Hooks::SaveRegisters(c);
    scale(0, LandingKeptAtMost.kind);
    Hooks::RestoreRegisters(c);
    replace(LandingKeptAtMost.entry, landing_kept_at_most);

    for (const auto& [step, scratch] : ConstantFactors) {
        const void* stub = c.getCurr();
        c.vbroadcastss(Xbyak::Xmm(scratch), dword[rip + code(step.constant)]);
        Hooks::SaveRegisters(c);
        scale(scratch, step.kind);
        Hooks::RestoreRegisters(c);
        c.vmulps(xmm0, xmm0, Xbyak::Xmm(scratch));
        replace(step.entry, stub);
    }

    for (const auto& [entry, speed] : WallPresses) {
        const void* wall_press = c.getCurr();
        c.vmulss(Xbyak::Xmm(speed), Xbyak::Xmm(speed), dword[rip + code(FrameShare)]);
        c.db(entry.bytes.data(), entry.size);
        replace(entry, wall_press);
    }
    Xbyak::Label wall_rest_step;
    for (const Hooks::Entry& entry : WallRests) {
        const void* wall_rest = c.getCurr();
        c.vmovss(xmm1, dword[rip + wall_rest_step]);
        c.vmulss(xmm1, xmm1, dword[rip + code(FrameShare)]);
        c.vaddss(xmm0, xmm0, xmm1);
        c.vxorps(xmm1, xmm1, xmm1);
        replace(entry, wall_rest);
    }
    c.L(wall_rest_step);
    c.dd(std::bit_cast<u32>(WallRest));

    Xbyak::Label half_frame;
    for (const Push& push : Pushes) {
        // The speed that stays is the one of the last 30 fps frame before the end, or of the frame
        // closest to it. The game writes rax, rcx, r8 and xmm0 before it reads them.
        const VAddr next = push.window + WindowBytes;
        const u32 jump = static_cast<u32>(push.held - next);
        const void* window = c.getCurr();
        c.cmp(edx, dword[r14 + push.end]);
        c.jae(code(push.held));
        c.mov(r8d, edx);
        c.mov(eax, dword[r14 + push.end]);
        c.dec(eax);
        c.xor_(edx, edx);
        c.mov(ecx, WholeFrameTime);
        c.div(ecx);
        c.mov(eax, dword[r14 + push.end]);
        c.sub(eax, edx);
        c.vmovss(xmm0, dword[rip + half_frame]);
        c.vmulss(xmm0, xmm0, dword[rip + code(FrameShare)]);
        c.vcvttss2si(ecx, xmm0);
        c.add(eax, ecx);
        c.mov(edx, r8d);
        c.cmp(edx, eax);
        c.jae(code(push.held));
        replace({push.window,
                 WindowBytes,
                 {0x41, 0x3b, 0x56, push.end, 0x0f, 0x83, static_cast<u8>(jump),
                  static_cast<u8>(jump >> 8), 0x00, 0x00}},
                window);

        const void* loss = c.getCurr();
        c.vmovss(xmm0, dword[r14 + push.part]);
        c.vmulss(xmm0, xmm0, dword[rip + code(FrameShare)]);
        c.vsubss(xmm0, xmm1, xmm0);
        replace({push.loss, 6, {0xc4, 0xc1, 0x72, 0x5c, 0x46, push.part}}, loss);
    }
    c.L(half_frame);
    c.dd(std::bit_cast<u32>(WholeFrameTime / 2.0f));

    const void* hop_fall = c.getCurr();
    Hooks::SaveRegisters(c);
    c.vbroadcastss(xmm1, dword[rip + code(FrameShare)]);
    c.vmulps(xmm1, xmm1, ptr[r14 + Up]);
    c.vsubps(xmm0, xmm0, xmm1);
    c.vmovaps(ptr[rsp], xmm0);
    Hooks::RestoreRegisters(c);
    replace(HopFall, hop_fall);

    if (!hooked) {
        LOG_ERROR(Render_Vulkan,
                  "GR2port: the steps of Kat's and her partners' moves are not the expected code");
    }
}

} // namespace Gr2Port::KatSteps
