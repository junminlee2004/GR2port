// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <bit>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/gravity_slide.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/settings.h"

namespace Gr2Port::GravitySlide {

namespace {

// The frames per second the steering's steps are made for.
constexpr float StepRate = 30.0f;

// FUN_008b3860, the slide's update, with the steering in xmm1, the stick's target in xmm2 and
// the style's fraction in xmm0: vmovss xmm3, [1.0] starts steering = steering * (1 - fraction) +
// target * fraction, which ends with the vaddss at FollowSum. The game writes xmm0 and xmm3
// before it reads them again.
constexpr Hooks::Entry Follow{0x8b6075, 8, {0xc5, 0xfa, 0x10, 0x1d, 0xcb, 0x18, 0x00, 0x01}};
constexpr VAddr FollowSum = 0x8b6089;

// FUN_008c2900, the slide's turn, with the steering in xmm6 and the amount it eases back by in
// xmm1: vmovss [r15 + 0x324], xmm2 stores their sum. The game reads the amount in xmm1 later.
constexpr Hooks::Entry Ease{0x8c2f63, 9, {0xc4, 0xc1, 0x7a, 0x11, 0x97, 0x24, 0x03, 0x00, 0x00}};
constexpr VAddr EaseNext = Ease.address + Ease.size;
constexpr u32 Steering = 0x324;

// FUN_008b3860 again: vpermilps xmm0, [rsp + 0x170], 0 broadcasts the step that takes Kat's
// velocity to the point where the ground test looks.
constexpr Hooks::Entry LookAhead{
    0x8b85bd, 11, {0xc4, 0xe3, 0x79, 0x04, 0x84, 0x24, 0x70, 0x01, 0x00, 0x00, 0x00}};
constexpr VAddr LookAheadNext = LookAhead.address + LookAhead.size;

// With the gap from that point to the ground in xmm0, the point in xmm1, Kat's position in xmm2
// and her velocity in xmm13: vmulps xmm0, xmm0, [share] takes 0.3 or 0.4 of the gap. The game adds
// the point, subtracts the position, and sets the velocity to cover the difference in this step.
// It writes xmm3 and xmm4 before it reads them again.
constexpr Hooks::Entry PullLess{0x8b870f, 8, {0xc5, 0xf8, 0x59, 0x05, 0xc9, 0x9f, 0xf8, 0x00}};
constexpr VAddr PullLessShare = 0x18426e0;
constexpr Hooks::Entry PullMore{0x8b8719, 8, {0xc5, 0xf8, 0x59, 0x05, 0xaf, 0x9f, 0xf8, 0x00}};
constexpr VAddr PullMoreShare = 0x18426d0;
constexpr VAddr PullNext = PullMore.address + PullMore.size;

// The slide's flag, at r13, of the frame in which Kat lands from a jump. The point is then the
// step's motion from her speed in the air: the game has cut the velocity for the landing already,
// and going to that point undoes the cut.
constexpr u32 Landing = 0x285;

// vsubps xmm1, xmm1, [r14 + 0x5f20] subtracts the position from the point, for the speed the game
// keeps along the new direction.
constexpr Hooks::Entry KeptMotion{
    0x8b87e1, 9, {0xc4, 0xc1, 0x70, 0x5c, 0x8e, 0x20, 0x5f, 0x00, 0x00}};
constexpr VAddr KeptMotionNext = KeptMotion.address + KeptMotion.size;

// The velocity of a bounce off a wall, in xmm0, is a new one: vmovaps [r13 + 0x50], xmm0 stores it.
// The style's numbers are at rsi + rdx. The game writes xmm1 before it reads it again.
constexpr Hooks::Entry NewBounce{0x8b9145, 6, {0xc4, 0xc1, 0x78, 0x29, 0x45, 0x50}};
constexpr VAddr NewBounceNext = NewBounce.address + NewBounce.size;

// The slide's velocities at r13: its own, a second one and the bounce. At r14, the velocity the
// last step moved Kat with: their sum and the shift of her body as she turns, made a velocity.
constexpr u32 OwnVelocity = 0x10;
constexpr u32 SecondVelocity = 0x30;
constexpr u32 Bounce = 0x50;
constexpr u32 AskedVelocity = 0x4cb0;

// The fraction of a bounce that is left after a 30 fps frame, 0.3, in the style's numbers.
constexpr u32 BounceLeft = 0x614;

// Before each use of the bounce: vmovss xmm0, [rax + rcx + 0x614] starts pow(that fraction, step),
// and the game multiplies the bounce by the result, in xmm0 at BounceFadeNext.
constexpr Hooks::Entry BounceFade{
    0x8b855a, 9, {0xc5, 0xfa, 0x10, 0x84, 0x08, 0x14, 0x06, 0x00, 0x00}};
constexpr VAddr BounceFadeNext = 0x8b8568;

// With the velocity that reaches the point in xmm3: vsubps xmm3, xmm3, [r13 + 0x30] leaves the
// slide's own velocity, which now holds the bounce too. The game writes xmm4 before it reads it
// again.
constexpr Hooks::Entry KeepBounce{0x8b873b, 6, {0xc4, 0xc1, 0x60, 0x5c, 0x5d, 0x30}};
constexpr VAddr KeepBounceNext = KeepBounce.address + KeepBounce.size;

// The slide's steering fades out over 0.55 s after a quick turn: vmulss xmm0, xmm0, [1 / 41250]
// makes the part of that time that is left, which multiplies the steering every frame. The game
// has called roundf just before, so no register it saves holds a value, and calls pow like this.
constexpr Hooks::Entry QuickTurnFade{0x8b51dd, 8, {0xc5, 0xfa, 0x59, 0x05, 0x7f, 0x27, 0x00, 0x01}};
constexpr VAddr QuickTurnFadeNext = QuickTurnFade.address + QuickTurnFade.size;
constexpr VAddr QuickTurnTime = 0x18b7964;
constexpr VAddr Pow = 0x17f8440;

// Without the left stick the steering goes back to its rest: vmovss xmm3, [rsi + rdx + 0x550]
// loads the part of the way that is left after a frame, 0.97 in every style. The fps patches hold
// that for this frame.
constexpr Hooks::Entry SteeringRest{
    0x8b5ff6, 9, {0xc5, 0xfa, 0x10, 0x9c, 0x16, 0x50, 0x05, 0x00, 0x00}};
constexpr VAddr SteeringRestNext = SteeringRest.address + SteeringRest.size;
constexpr VAddr SteeringKept = 0x1f7c8e0;

// The left stick leans Kat forward or back: vpermilps xmm1, xmm0, 0 takes the angle the slide adds
// each frame, while the ground pulls her upright by the frame's time.
constexpr Hooks::Entry Lean{0x8b96f3, 6, {0xc4, 0xe3, 0x79, 0x04, 0xc8, 0x00}};
constexpr VAddr LeanNext = Lean.address + Lean.size;

// FUN_008af9d0, how the ground turns Kat in a slide: while a count is not 0, the ground
// turns her about five times faster. A test in each frame raises it or sets it to 0. If it is 0,
// the ground has to be within 25 degrees of her up direction: mov eax, [rbx + 0x5550]. If not, the
// contact must not be a step from the last one, compared to the way between them. vmulps xmm3,
// xmm2, xmm4 and vpermilps xmm5, xmm3, 0 start that, with the last contact and its normal, moved
// with the ground, in xmm4 and xmm2.
constexpr Hooks::Entry Stick{0x8b12de, 6, {0x8b, 0x83, 0x50, 0x55, 0x00, 0x00}};
constexpr Hooks::Entry StayStuck{
    0x8b11b3, 10, {0xc5, 0xe8, 0x59, 0xdc, 0xc4, 0xe3, 0x79, 0x04, 0xeb, 0x00}};
constexpr VAddr AfterStickTest = 0x8b13d3;
constexpr u32 LastContact = 0x180;
constexpr u32 LastNormal = 0x190;
// The game compares this field of Kat with 0 before StayStuck and uses the flags after it.
constexpr u32 SpecialForm = 0x5e44;

// FUN_00bc5cb0, the job that breaks a panel of glass after Kat touches it: vmovss [rcx + 0x18],
// xmm0 stores the job's time. The game does not read xmm0 again.
constexpr Hooks::Entry BreakTime{0xbc5f97, 5, {0xc5, 0xfa, 0x11, 0x41, 0x18}};
constexpr VAddr BreakTimeNext = BreakTime.address + BreakTime.size;
constexpr u32 JobTime = 0x18;

// The frames beyond the job's time until the ground goes from under Kat: the job sees the touch
// a frame late, and the ground test the break.
constexpr float BreakFrames = 2.0f;

// The stack bytes a stub moves down by to keep a ymm register: the red zone and the register.
constexpr u32 KeptBytes = 0xa0;

// The stubs and their constants.
constexpr size_t StubBytes = 1100;

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    const auto code = [module_base](VAddr address) { return Hooks::Code(module_base, address); };
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the gravity slide's hooks");
        return;
    }
    Xbyak::Label step_rate, one, two, half, third;

    // With f the step's time in 30 fps frames, a fraction a of a frame becomes 1 - (1 - a)^f, by
    // its series f * a * (1 + (1 - f) * a / 2 * (1 + (2 - f) * a / 3)): at 30 fps it is a itself.
    const void* follow = c.getCurr();
    c.lea(rsp, ptr[rsp - KeptBytes]);
    c.vmovups(ptr[rsp], ymm4);
    c.vmovss(xmm3, dword[rip + code(StepTime)]);
    c.vmulss(xmm3, xmm3, dword[rip + step_rate]);
    c.vminss(xmm3, xmm3, dword[rip + one]);
    c.vmovss(xmm4, dword[rip + two]);
    c.vsubss(xmm4, xmm4, xmm3);
    c.vmulss(xmm4, xmm4, xmm0);
    c.vmulss(xmm4, xmm4, dword[rip + third]);
    c.vaddss(xmm4, xmm4, dword[rip + one]);
    c.vmulss(xmm4, xmm4, xmm0);
    c.vmulss(xmm4, xmm4, dword[rip + half]);
    c.vmulss(xmm0, xmm0, xmm3);
    c.vsubss(xmm3, xmm3, dword[rip + one]);
    c.vmulss(xmm4, xmm4, xmm3);
    c.vmovss(xmm3, dword[rip + one]);
    c.vsubss(xmm3, xmm3, xmm4);
    c.vmulss(xmm0, xmm0, xmm3);
    // The game's own step, with the new fraction in xmm0.
    c.vmovss(xmm3, dword[rip + one]);
    c.vsubss(xmm3, xmm3, xmm0);
    c.vmulss(xmm0, xmm2, xmm0);
    c.vmulss(xmm1, xmm1, xmm3);
    c.vmovups(ymm4, ptr[rsp]);
    c.lea(rsp, ptr[rsp + KeptBytes]);
    c.jmp(code(FollowSum));

    // The amount times f, then the game's own sum and store.
    const void* ease = c.getCurr();
    c.vmovss(xmm2, dword[rip + code(StepTime)]);
    c.vmulss(xmm2, xmm2, dword[rip + step_rate]);
    c.vminss(xmm2, xmm2, dword[rip + one]);
    c.vmulss(xmm1, xmm1, xmm2);
    c.vaddss(xmm2, xmm6, xmm1);
    c.vmovss(dword[r15 + Steering], xmm2);
    c.jmp(code(EaseNext));

    c.L(step_rate);
    c.dd(std::bit_cast<u32>(StepRate));
    c.L(one);
    c.dd(std::bit_cast<u32>(1.0f));
    c.L(two);
    c.dd(std::bit_cast<u32>(2.0f));
    c.L(half);
    c.dd(std::bit_cast<u32>(0.5f));
    c.L(third);
    c.dd(std::bit_cast<u32>(1.0f / 3.0f));

    if (Hooks::Replace(module_base, Follow, c, capacity, follow) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, Ease, c, capacity, ease) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the gravity slide's steering is not the expected code");
        return;
    }

    // At the game's own 30 fps the slide keeps the stock ground step.
    if (Settings::Get().game.frame_rate == 30) {
        return;
    }
    Xbyak::Label break_frames;

    // The ground test looks as far ahead as in a 30 fps frame. The step's time over FrameShare is
    // a 30 fps frame at the current time scale.
    const void* look_ahead = c.getCurr();
    c.vmovss(xmm0, dword[rip + code(StepTime)]);
    c.vdivss(xmm0, xmm0, dword[rip + code(FrameShare)]);
    c.vshufps(xmm0, xmm0, xmm0, 0);
    c.jmp(code(LookAheadNext));

    // A step of f 30 fps frames takes f of a frame's change of speed, which is f^2 of the share of
    // the gap. The point and the position become the step's motion and zero, because a slow
    // slide's velocity rebuilt from positions stops growing at high frame rates, from rounding.
    const auto pull = [&](VAddr share) {
        Xbyak::Label moved;
        const void* stub = c.getCurr();
        c.vsubps(xmm1, xmm1, xmm2);
        c.cmp(byte[r13 + Landing], 0);
        c.jne(moved);
        c.vbroadcastss(xmm1, dword[rip + code(StepTime)]);
        c.vmulps(xmm1, xmm1, xmm13);
        c.L(moved);
        c.vxorps(xmm2, xmm2, xmm2);
        c.vbroadcastss(xmm3, dword[rip + code(FrameShare)]);
        c.vmulps(xmm0, xmm0, xmm3);
        c.vmulps(xmm0, xmm0, xmm3);
        c.vmulps(xmm0, xmm0, xword[rip + code(share)]);
        c.jmp(code(PullNext));
        return stub;
    };
    const void* pull_less = pull(PullLessShare);
    const void* pull_more = pull(PullMoreShare);

    // xmm1 already holds the step's motion.
    const void* kept_motion = c.getCurr();
    c.jmp(code(KeptMotionNext));

    // A bounce is 2 to 4 times the velocity the wall took. Kat can turn onto a wall in one step,
    // and the shift of her body, about a metre, is then a velocity that grows with the frame rate.
    // The bounce is scaled to that of a 30 fps frame, where the shift counts f as much.
    const void* new_bounce = c.getCurr();
    c.lea(rsp, ptr[rsp - KeptBytes]);
    c.vmovups(ptr[rsp], ymm2);
    c.vmovaps(xmm1, xword[r13 + OwnVelocity]);
    c.vaddps(xmm1, xmm1, xword[r13 + SecondVelocity]);
    c.vaddps(xmm1, xmm1, xword[r13 + Bounce]);
    c.vsubps(xmm1, xmm1, xword[r14 + AskedVelocity]);
    c.vbroadcastss(xmm2, dword[rip + code(FrameShare)]);
    c.vmulps(xmm2, xmm2, xmm1);
    c.vsubps(xmm1, xmm1, xmm2);
    c.vmovaps(xmm2, xword[r14 + AskedVelocity]);
    c.vaddps(xmm1, xmm1, xmm2);
    c.vdpps(xmm1, xmm1, xmm1, 0x7f);
    c.vdpps(xmm2, xmm2, xmm2, 0x7f);
    c.vdivps(xmm1, xmm1, xmm2);
    c.vsqrtps(xmm1, xmm1);
    c.vbroadcastss(xmm2, dword[rip + one]);
    c.vminps(xmm1, xmm1, xmm2);
    c.vmulps(xmm0, xmm0, xmm1);
    c.vmovups(ymm2, ptr[rsp]);
    c.lea(rsp, ptr[rsp + KeptBytes]);

    // With p the fraction of a bounce left after a 30 fps frame, a step of f such frames takes
    // f * (1 - p) of it away and adds f of the rest to the slide's velocity. A new bounce is
    // divided by (1 - f) / p + f, so that its first use is p of it and it adds up as at 30 fps.
    c.vmovss(xmm1, dword[rip + one]);
    c.vsubss(xmm1, xmm1, dword[rip + code(FrameShare)]);
    c.vdivss(xmm1, xmm1, dword[rsi + rdx + BounceLeft]);
    c.vaddss(xmm1, xmm1, dword[rip + code(FrameShare)]);
    c.vshufps(xmm1, xmm1, xmm1, 0);
    c.vdivps(xmm0, xmm0, xmm1);
    c.vmovaps(xword[r13 + Bounce], xmm0);
    c.jmp(code(NewBounceNext));

    const void* bounce_fade = c.getCurr();
    c.vmovss(xmm1, dword[rip + one]);
    c.vsubss(xmm0, xmm1, dword[rax + rcx + BounceLeft]);
    c.vmulss(xmm0, xmm0, dword[rip + code(FrameShare)]);
    c.vsubss(xmm0, xmm1, xmm0);
    c.jmp(code(BounceFadeNext));

    const void* keep_bounce = c.getCurr();
    c.vsubps(xmm3, xmm3, xword[r13 + SecondVelocity]);
    c.vsubps(xmm3, xmm3, xword[r13 + Bounce]);
    c.vbroadcastss(xmm4, dword[rip + code(FrameShare)]);
    c.vmulps(xmm4, xmm4, xword[r13 + Bounce]);
    c.vaddps(xmm3, xmm3, xmm4);
    c.jmp(code(KeepBounceNext));

    // The job's time gains what its frames lose against 30 fps frames.
    const void* break_time = c.getCurr();
    c.lea(rsp, ptr[rsp - KeptBytes]);
    c.vmovups(ptr[rsp], ymm1);
    c.vmovss(xmm1, dword[rip + code(StepTime)]);
    c.vdivss(xmm1, xmm1, dword[rip + code(FrameShare)]);
    c.vsubss(xmm1, xmm1, dword[rip + code(StepTime)]);
    c.vmulss(xmm1, xmm1, dword[rip + break_frames]);
    c.vaddss(xmm0, xmm0, xmm1);
    c.vmovups(ymm1, ptr[rsp]);
    c.lea(rsp, ptr[rsp + KeptBytes]);
    c.vmovss(dword[rcx + JobTime], xmm0);
    c.jmp(code(BreakTimeNext));

    c.L(break_frames);
    c.dd(std::bit_cast<u32>(BreakFrames));

    const void* quick_turn_fade = c.getCurr();
    c.vmulss(xmm0, xmm0, dword[rip + code(QuickTurnTime)]);
    c.vmovss(xmm1, dword[rip + code(FrameShare)]);
    c.call(code(Pow));
    c.jmp(code(QuickTurnFadeNext));

    const void* steering_rest = c.getCurr();
    c.vmovss(xmm3, dword[rip + code(SteeringKept)]);
    c.jmp(code(SteeringRestNext));

    const void* lean = c.getCurr();
    c.vmulss(xmm0, xmm0, dword[rip + code(FrameShare)]);
    c.vshufps(xmm1, xmm0, xmm0, 0);
    c.jmp(code(LeanNext));

    // The way between two contacts is that of a 30 fps frame: over the shorter way of a high frame
    // rate's frame, a low kerb was a step, and the slide lost its hold on the ground.
    const void* stick = c.getCurr();
    c.test(byte[rip + code(WholeFrame)], 1);
    c.jz(code(AfterStickTest));
    c.db(Stick.bytes.data(), Stick.size);
    c.jmp(code(Stick.address + Stick.size));

    Xbyak::Label whole_frame;
    const void* stay_stuck = c.getCurr();
    c.test(byte[rip + code(WholeFrame)], 1);
    c.jnz(whole_frame);
    c.vmovaps(xword[r14 + LastContact], xmm4);
    c.vmovaps(xword[r14 + LastNormal], xmm2);
    c.jmp(code(AfterStickTest));
    c.L(whole_frame);
    c.db(StayStuck.bytes.data(), StayStuck.size);
    c.cmp(dword[rbx + SpecialForm], 0);
    c.jmp(code(StayStuck.address + StayStuck.size));

    if (Settings::Get().game.frame_rate > 30 &&
        (Hooks::Replace(module_base, Stick, c, capacity, stick) != Hooks::Result::Hooked ||
         Hooks::Replace(module_base, StayStuck, c, capacity, stay_stuck) !=
             Hooks::Result::Hooked)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the gravity slide's hold is not the expected code");
        return;
    }
    if (Hooks::Replace(module_base, LookAhead, c, capacity, look_ahead) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, PullLess, c, capacity, pull_less) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, PullMore, c, capacity, pull_more) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, KeptMotion, c, capacity, kept_motion) !=
            Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the gravity slide's ground is not the expected code");
        return;
    }
    if (Hooks::Replace(module_base, NewBounce, c, capacity, new_bounce) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, BounceFade, c, capacity, bounce_fade) !=
            Hooks::Result::Hooked ||
        Hooks::Replace(module_base, KeepBounce, c, capacity, keep_bounce) !=
            Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the gravity slide's bounce is not the expected code");
        return;
    }
    if (Hooks::Replace(module_base, BreakTime, c, capacity, break_time) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the glass's break time is not the expected code");
        return;
    }
    if (Hooks::Replace(module_base, QuickTurnFade, c, capacity, quick_turn_fade) !=
            Hooks::Result::Hooked ||
        Hooks::Replace(module_base, SteeringRest, c, capacity, steering_rest) !=
            Hooks::Result::Hooked ||
        Hooks::Replace(module_base, Lean, c, capacity, lean) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the gravity slide's turns are not the expected code");
    }
}

} // namespace Gr2Port::GravitySlide
