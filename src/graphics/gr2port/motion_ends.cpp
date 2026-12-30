// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/game_memory.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/motion_ends.h"

namespace Gr2Port::MotionEnds {

namespace {

// FUN_008f6430 for Kat and FUN_010fb570 for the other characters, for each motion of a layer:
// mov edx, [rcx + 0x3c] loads how many more times the motion plays, 0 for once, and add eax, r15d
// adds the layer's step in ticks to the playhead in eax. esi holds the motion's length in ticks, at
// least 1. The game writes r13d, xmm5 and xmm7 before it reads them again. For the others these are
// rbx, r12d and edi, and ecx, xmm4 and xmm6.
constexpr Hooks::Entry Advance{0x8fb830, 6, {0x8b, 0x51, 0x3c, 0x44, 0x01, 0xf8}};
constexpr Hooks::Entry OthersAdvance{0x10fb651, 6, {0x8b, 0x53, 0x3c, 0x44, 0x01, 0xe0}};

constexpr float Half = 0.5f;
constexpr float One = 1.0f;

// The three stubs and their constants.
constexpr size_t StubBytes = 256;

// FUN_013ce840, for each motion in a pose: its call of FUN_014eea30(time, pose, clip, skeleton).
// rbx holds the motion, and [rbp - 0x178] where the pose's travel goes, 0 for a pose without it.
constexpr Hooks::Entry PoseCall{0x13cec8f, 5, {0xe8, 0x9c, 0xfd, 0x11, 0x00}};
constexpr VAddr SamplePose = 0x14eea30;
constexpr s32 PoseTravel = 0x178;

// void FUN_007a26a0(float time, float* joint, clip, skeleton, u16 track) reads one track of a clip:
// a rotation, a place and a size, of four floats each.
constexpr VAddr SampleTrack = 0x7a26a0;

// In a clip: the offset, from its own place, of the extra data, which holds the travel's data. Each
// starts with its tag, and the travel's track follows the second one.
constexpr u64 ClipExtra = 0x54;
constexpr u32 ExtraTag = 0x54413032;
constexpr u32 TravelTag = 0x4c6f636f;

// The ticks of a 30 fps frame.
constexpr s32 FrameTicks = 100;
// The frame rate patches' test for a first key that lies on its side.
constexpr float LyingTurn = 0.7f;

// bool FUN_013cdf30(float blend, player, u32 layer, u32 motion, s32 repeats, u32 flags): plays a
// motion on a layer. The motion fades in over blend seconds of motion time while the layer's last
// motion fades out over the same time, and a blend of 0 replaces that motion at once.
constexpr Hooks::Entry Play{0x13cdf30, 6, Hooks::FramePrologue};

// The puppet the player controls. Its motion controller at + 0x478 plays motions at + 0x70.
constexpr VAddr Puppet = 0x1f30190;
constexpr u64 PuppetMotions = 0x478;
constexpr u64 MotionsPlayer = 0x70;

// From the player: the rate of motion time, and the vector of layers (begin + 8, end + 0x10).
constexpr u64 PlayerRate = 0x40;
constexpr u64 PlayerLayers = 0x38;

// A layer: its rate, and its list of motions, whose node at + 0x28 is the last one or the list's
// head at + 8. A node points to its motion at + 0x18.
constexpr u64 LayerRate = 0x4c;
constexpr u64 LayerHead = 0x08;
constexpr u64 LayerLast = 0x28;
constexpr u64 NodeMotion = 0x18;

// A motion: its length and playhead in ticks, and how many more times it plays and has played,
// fewer than 0 for always.
constexpr u64 MotionLength = 0x38;
constexpr u64 MotionRepeats = 0x3c;
constexpr u64 MotionPlayhead = 0x40;
constexpr u64 MotionPlayed = 0x44;

constexpr float FrameRate = 30.0f;

// FUN_00978380(float time, events, u32 motion, ..., callback) runs a character's events once a
// frame for the last motion of its puppet's first layer, at time, its playhead in seconds: an
// event fires once its start is at most time + EventSlack. For another motion, or a playhead that
// went back, it first runs the callback, for the player's characters FUN_0090d250(character, u32
// motion), which ends the last motion's effects and stops its sounds.
constexpr Hooks::Entry EventUpdate{0x978380, 6, Hooks::FramePrologue};
constexpr Hooks::Entry EventsEnded{0x90d250, 6, Hooks::FramePrologue};
// FUN_0090d380(character), which the game calls on its own, has the same body as FUN_0090d250.
constexpr Hooks::Entry EventsCleared{0x90d380, 6, Hooks::FramePrologue};
constexpr u64 CharacterPuppet = 0x210;
constexpr u64 CharacterEvents = 0x4fb0;
constexpr u64 CharacterSounds = 0x5c20;
constexpr u64 CharacterSoundsEnd = 0x5c28;
constexpr float TickSeconds = 0.00033333333f;
constexpr float EventSlack = 0.000333f;

// void FUN_014e1580(float fade, s32 sound): stops a sound, or releases it when it has a release.
constexpr VAddr StopSound = 0x14e1580;

using PlayFunction = u64 PS4_SYSV_ABI (*)(float blend, u64 player, u64 layer, u64 motion,
                                          u64 repeats, u64 flags);
using EventsEndedFunction = void PS4_SYSV_ABI (*)(u64 character, u64 motion);
using StopFunction = void PS4_SYSV_ABI (*)(float fade, s32 sound);
using PoseFunction = void PS4_SYSV_ABI (*)(float time, u64 pose, u64 clip, u64 skeleton);
using TrackFunction = void PS4_SYSV_ABI (*)(float time, float* joint, u64 clip, u64 skeleton,
                                            u64 track);

VAddr g_module_base = 0;
PlayFunction g_play = nullptr;
EventsEndedFunction g_events_ended = nullptr;
StopFunction g_stop = nullptr;
PoseFunction g_sample_pose = nullptr;
TrackFunction g_sample_track = nullptr;

// The motion that last replaced an ended one at once on the first layer of Kat's motion player.
std::atomic<u64> g_replacing{0};

// The sounds of Kat's replaced motion, held until her events, g_held_events or 0 when none are
// held, find the new one g_held_until seconds in.
std::mutex g_held_mutex;
std::vector<s32> g_held;
std::atomic<u64> g_held_events{0};
std::atomic<float> g_held_until{0.0f};

// The layer at index of Kat's motion player, or 0 when player is another one or has no such
// layer.
u64 KatLayer(u64 player, u32 index) {
    const u64 puppet = Load<u64>(g_module_base + Puppet - Hooks::CodeBase);
    if (puppet == 0 || Load<u64>(puppet + PuppetMotions) + MotionsPlayer != player) {
        return 0;
    }
    const u64 layers = Load<u64>(player + PlayerLayers);
    const u64 begin = Load<u64>(layers + 8);
    if (index >= (Load<u64>(layers + 0x10) - begin) / sizeof(u64)) {
        return 0;
    }
    return Load<u64>(begin + index * sizeof(u64));
}

// The layer's last motion, or 0 when it has none.
u64 LastMotion(u64 layer) {
    const u64 node = Load<u64>(layer + LayerLast);
    if (node == 0 || node == layer + LayerHead) {
        return 0;
    }
    return Load<u64>(node + NodeMotion);
}

// Whether the layer's last motion has played to its end and holds its last pose.
bool LastMotionEnded(u64 layer) {
    const u64 motion = LastMotion(layer);
    if (motion == 0) {
        return false;
    }
    const s32 repeats = Load<s32>(motion + MotionRepeats);
    return repeats >= 0 && Load<s32>(motion + MotionPlayed) >= repeats &&
           Load<s32>(motion + MotionPlayhead) >= Load<s32>(motion + MotionLength);
}

// Stops the held sounds when events are the events that hold them.
void StopHeld(u64 events) {
    std::vector<s32> sounds;
    {
        std::scoped_lock lock{g_held_mutex};
        if (events != g_held_events) {
            return;
        }
        sounds.swap(g_held);
        g_held_events = 0;
    }
    for (const s32 sound : sounds) {
        Core::Recompiled::Call(g_stop, 0.0f, sound);
    }
}

// Before each event update: the one that finds Kat's new motion far enough in stops the held
// sounds before her events fire.
void PS4_SYSV_ABI OnEventUpdate(u32, const Hooks::Registers* registers, u64) {
    if (registers->rdi != g_held_events.load(std::memory_order_relaxed)) {
        return;
    }
    float time;
    std::memcpy(&time, &registers->xmm0, sizeof(time));
    if (time + EventSlack >= g_held_until.load(std::memory_order_relaxed)) {
        StopHeld(registers->rdi);
    }
}

// A character's events found another motion. When it is Kat's, replaced an ended one at once and is
// less than one 30 fps frame in, the replaced motion's sounds are held until it is that far in, as
// at 30 fps. Their effects still end here.
void PS4_SYSV_ABI OnEventsEnded(u64 character, u64 motion) {
    const u64 events = Load<u64>(character + CharacterEvents);
    StopHeld(events);
    const u64 player =
        Load<u64>(Load<u64>(character + CharacterPuppet) + PuppetMotions) + MotionsPlayer;
    const u64 layer = KatLayer(player, 0);
    if (layer != 0) {
        const u64 replacing = g_replacing.exchange(0);
        // The step's time over FrameShare is a 30 fps frame at the current time scale.
        const float frame = Load<float>(player + PlayerRate) * Load<float>(layer + LayerRate) *
                            Load<float>(g_module_base + StepTime - Hooks::CodeBase) /
                            Load<float>(g_module_base + FrameShare - Hooks::CodeBase);
        const u64 begin = Load<u64>(character + CharacterSounds);
        const u64 end = Load<u64>(character + CharacterSoundsEnd);
        if (replacing != 0 && LastMotion(layer) == replacing && end > begin &&
            static_cast<float>(Load<s32>(replacing + MotionPlayhead)) * TickSeconds + EventSlack <
                frame) {
            std::scoped_lock lock{g_held_mutex};
            for (u64 at = begin; at < end; at += sizeof(s32)) {
                g_held.push_back(Load<s32>(at));
            }
            g_held_until = frame;
            g_held_events = events;
            Store<u64>(character + CharacterSoundsEnd, begin);
        }
    }
    Core::Recompiled::Call(g_events_ended, character, motion);
}

// The game clears a character's events on its own: the held sounds stop with the others.
void PS4_SYSV_ABI OnEventsCleared(u32, const Hooks::Registers* registers, u64) {
    if (g_held_events.load(std::memory_order_relaxed) != 0) {
        StopHeld(Load<u64>(registers->rdi + CharacterEvents));
    }
}

// Kat's strides hold their first pose until tick 100, where 30 fps first shows them: above 30 fps
// the bones jump to it and stand still. A motion that replaces an ended one at once fades in over
// one 30 fps frame of motion time instead. The ended motion adds nothing to Kat's travel.
u64 PS4_SYSV_ABI OnPlay(float blend, u64 player, u64 layer, u64 motion, u64 repeats, u64 flags) {
    u64 replaced = 0;
    if (blend == 0.0f) {
        const u64 kat_layer = KatLayer(player, static_cast<u32>(layer));
        if (kat_layer != 0 && LastMotionEnded(kat_layer)) {
            blend =
                Load<float>(player + PlayerRate) * Load<float>(kat_layer + LayerRate) / FrameRate;
            // Her events follow her first layer.
            if (layer == 0) {
                replaced = kat_layer;
            }
        }
    }
    const u64 played = Core::Recompiled::Call(g_play, blend, player, layer, motion, repeats, flags);
    if (replaced != 0) {
        g_replacing = LastMotion(replaced);
    }
    return played;
}

// Whether the clip has a travel track whose first key stands upright.
bool StartsUpright(u64 clip, u64 skeleton) {
    const u32 extra_offset = Load<u32>(clip + ClipExtra);
    const u64 extra = clip + ClipExtra + extra_offset;
    if (extra_offset == 0 || Load<u32>(extra) != ExtraTag) {
        return false;
    }
    const u32 travel_offset = Load<u32>(extra + 4);
    const u64 travel = extra + 4 + travel_offset;
    if (travel_offset == 0 || Load<u32>(travel) != TravelTag) {
        return false;
    }
    alignas(32) std::array<float, 12> joint;
    Core::Recompiled::Call(g_sample_track, 0.0f, joint.data(), clip, skeleton,
                           u64{Load<u16>(travel + 4)});
    return std::abs(joint[0]) <= LyingTurn;
}

// The frame rate patches pose a motion's first 30 fps frame as its end, since some motions' first
// keys are not poses. A pose that moves its character then moves it a whole such frame at once.
void PS4_SYSV_ABI OnPose(float time, u64 pose, u64 clip, u64 skeleton, u64 motion, u64 travel) {
    const s32 playhead = Load<s32>(motion + MotionPlayhead);
    if (travel != 0 && playhead > 0 && playhead < FrameTicks && StartsUpright(clip, skeleton)) {
        time = static_cast<float>(playhead) * TickSeconds;
    }
    Core::Recompiled::Call(g_sample_pose, time, pose, clip, skeleton);
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    const auto code = [module_base](VAddr address) { return Hooks::Code(module_base, address); };
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the hooks of the motions' ends");
        return;
    }
    Xbyak::Label half, one;
    // The steps left at about the game step, at least 1, and the rest of the motion split into
    // that many.
    const auto split_rest = [&](const Hooks::Entry& entry, const Xbyak::Reg64& motion,
                                const Xbyak::Reg32& length, const Xbyak::Reg32& step,
                                const Xbyak::Reg32& rest, const Xbyak::Xmm& ticks,
                                const Xbyak::Xmm& steps) {
        Xbyak::Label game_step;
        const void* stub = c.getCurr();
        const u8* next = code(entry.address + entry.size);
        c.mov(edx, dword[motion + MotionRepeats]);
        c.test(edx, edx);
        c.jne(game_step);
        c.test(step, step);
        c.jle(game_step);
        c.mov(rest, length);
        c.sub(rest, eax);
        c.jle(game_step);
        c.vcvtsi2ss(ticks, ticks, rest);
        c.vcvtsi2ss(steps, steps, step);
        c.vdivss(steps, ticks, steps);
        c.vaddss(steps, steps, dword[rip + half]);
        c.vroundss(steps, steps, steps, 1);
        c.vmaxss(steps, steps, dword[rip + one]);
        c.vdivss(ticks, ticks, steps);
        c.vaddss(ticks, ticks, dword[rip + half]);
        c.vcvttss2si(rest, ticks);
        c.add(eax, rest);
        c.jmp(next);
        c.L(game_step);
        c.add(eax, step);
        c.jmp(next);
        return stub;
    };
    const void* advance = split_rest(Advance, rcx, esi, r15d, r13d, xmm5, xmm7);
    const void* others_advance = split_rest(OthersAdvance, rbx, edi, r12d, ecx, xmm4, xmm6);
    const void* pose = c.getCurr();
    c.mov(rcx, rbx);
    c.mov(r8, ptr[rbp - PoseTravel]);
    c.mov(rax, reinterpret_cast<u64>(&OnPose));
    c.call(rax);
    c.jmp(code(PoseCall.address + PoseCall.size));
    c.L(half);
    c.dd(std::bit_cast<u32>(Half));
    c.L(one);
    c.dd(std::bit_cast<u32>(One));
    if (Hooks::Replace(module_base, Advance, c, capacity, advance) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, OthersAdvance, c, capacity, others_advance) !=
            Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the motions' advance is not the expected code");
        return;
    }
    g_sample_pose = reinterpret_cast<PoseFunction>(module_base + SamplePose - Hooks::CodeBase);
    g_sample_track = reinterpret_cast<TrackFunction>(module_base + SampleTrack - Hooks::CodeBase);
    if (Hooks::Replace(module_base, PoseCall, c, capacity, pose) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the motions' poses are not the expected code");
        return;
    }
    g_module_base = module_base;
    if (!Hooks::Replace(module_base, Play, c, capacity, &OnPlay, g_play)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the motions' play is not the expected code");
        return;
    }
    // The observers do nothing until OnEventsEnded holds sounds, so it goes in last.
    g_stop = reinterpret_cast<StopFunction>(module_base + StopSound - Hooks::CodeBase);
    if (!Hooks::Hooked(
            Hooks::ObserveEntry(module_base, EventUpdate, c, capacity, &OnEventUpdate, 0)) ||
        !Hooks::Hooked(
            Hooks::ObserveEntry(module_base, EventsCleared, c, capacity, &OnEventsCleared, 0)) ||
        !Hooks::Replace(module_base, EventsEnded, c, capacity, &OnEventsEnded, g_events_ended)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the motions' events are not the expected code");
    }
}

} // namespace Gr2Port::MotionEnds
