// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <mutex>
#include <string_view>
#include <vector>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "core/game_check/game_patches.h"
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/game_memory.h"
#include "graphics/gr2port/growable_table.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/menu_kit.h"
#include "graphics/gr2port/script_timers.h"
#include "graphics/gr2port/settings.h"

namespace Gr2Port::ScriptTimers {

namespace {

// void LoadFunction(LoadState*, Proto*) of Lua 5.2's undump: it fills the function, and calls
// itself for each function inside it.
constexpr Hooks::Entry LoadFunction{0x79b3e0, 6, Hooks::FramePrologue};

// void luaF_freeproto(lua_State*, Proto*).
constexpr Hooks::Entry FreeFunction{0x78c4b0, 6, Hooks::FramePrologueR14};

// A Lua function: its constants, the functions inside it, the count of both, its instruction count
// and its first and last line.
constexpr u64 Constants = 0x10;
constexpr u64 Code = 0x18;
constexpr u64 Functions = 0x20;
constexpr u64 ConstantCount = 0x54;
constexpr u64 CodeSize = 0x58;
constexpr u64 FunctionCount = 0x60;
constexpr u64 FirstLine = 0x68;
constexpr u64 LastLine = 0x6c;

// A constant: its value, then its type. A string's characters follow its header, which holds
// the length.
constexpr u64 ConstantBytes = 0x10;
constexpr u64 ConstantType = 0x8;
constexpr u32 NumberType = 3;
constexpr u32 StringType = 4;
constexpr u32 TypeMask = 0xf;
constexpr u64 StringLength = 0x10;
constexpr u64 StringCharacters = 0x18;

// What names a function of the game's scripts: its first and last line and its instruction count.
struct ScriptFunction {
    u32 first_line;
    u32 last_line;
    u32 code_size;
    bool operator==(const ScriptFunction&) const = default;
};

// A script function that adds step to a counter once each time it runs, and a string
// constant it holds.
struct Timer {
    ScriptFunction script;
    std::string_view name;
    double step;
};

constexpr std::array Timers{
    // ep04_com_a.lua, _RESET_TIMER_DAT.Check: the 1200 calls to the next shuffle of the targets in
    // Episode 4's contest with Fi. Two tasks call it once a frame each.
    Timer{{1056, 1068, 20}, "_RESET_TIMER_DAT", -1.0},
    // le_rainbow.lua, LeRainbow._setCountTime's task: the 18000 calls the rainbow stays up.
    Timer{{233, 245, 19}, "time", 1.0},
    // ep06_e.lua: once a frame each burning fire adds a rate to des_point, the damage to Lei Elgona
    // out of 100. The rate is one of four, by how many enemies are left.
    Timer{{708, 777, 111}, "des_point", 0.001},
    Timer{{708, 777, 111}, "des_point", 0.0015},
    Timer{{708, 777, 111}, "des_point", 0.002},
    Timer{{708, 777, 111}, "des_point", 0.003},
};

// Fn_challengeStart of ChallengeCommon.lua, which starts every challenge. The story missions call
// the same countdown from functions of their own.
constexpr ScriptFunction ChallengeStart{1596, 1664, 84};

// The seconds these tasks of a challenge wait before they show its counters, as long as the
// countdown takes to reach "Start".
constexpr std::array CountdownWaits{
    // ChallengeCommon.lua, Fn_counterViewDelay's task: the timer and the score.
    Timer{{1406, 1409, 7}, "Fn_counterView", 3.0},
    // cm11.lua: the caution meter.
    Timer{{745, 753, 19}, "RAC_CautionLevel", 3.0},
};

// photoghostmanager2.lua, and its function that removes the figure of another player's photo. The
// function first waits for the task that makes the figure. When the world closes, the script ends
// that task, then calls the function: the wait would never end, and the world would never close.
constexpr ScriptFunction GhostScript{0, 0, 108};
constexpr ScriptFunction GhostRemoval{339, 392, 91};
constexpr u32 GhostRemovalIndex = 5;
constexpr std::string_view GhostScriptEnds = "_exit_sandbox";

// An instruction of a script function, as the script has it and as it runs here.
struct Rewrite {
    u32 pc;
    u32 script;
    u32 rewritten;
};

// Each pass of the wait first checks GhostScriptEnds and leaves the wait once it is set. The check
// takes the place of a debug message in an early return, and of the message's constant.
constexpr std::array GhostWait{
    Rewrite{3, 0x00408086, 0x0080001f},  // The early return.
    Rewrite{4, 0x0000c0c1, 0x0040c086},  // Gets the global the constant names.
    Rewrite{5, 0x0100409d, 0x0000409b},  // Tests it,
    Rewrite{6, 0x0080001f, 0x80018017},  // and jumps past the wait when it is set.
    Rewrite{13, 0x7ffe4017, 0x7ffd4017}, // The wait's jump back, now to the check.
};
constexpr u32 GhostMessageConstant = 3;

// int FUN_011c0890(lua_State*): the scripts' countDownStart, which plays the countdown.
constexpr Hooks::Entry CountDownStart{0x11c0890, 6, Hooks::FramePrologue};

// The countdown, which a pointer's target holds: its clip, the node and the index of its animation,
// what it plays and the 30 fps frames it has counted. It beeps at 0, 30 and 60 and plays the sound
// of "Start" at StartSound. The animation covers its "1" just before StartShown, in seconds.
constexpr VAddr CountdownHolder = 0x1eed5f0;
constexpr u64 HeldCountdown = 0x8;
constexpr u64 CountdownClip = 0x10;
constexpr u64 CountdownNode = 0x1c;
constexpr u64 CountdownAnimation = 0x20;
constexpr u64 CountdownPlays = 0x34;
constexpr u64 CountdownFrames = 0x40;
constexpr u32 PlaysStart = 0;
constexpr u32 StartSound = 90;
constexpr float StartShown = 95.0f / 30.0f;

// The step constant of a loaded timer function.
struct Loaded {
    u64 function;
    double* constant;
    double step;
};

// A count of 30 fps frames in a script function that runs every frame, and the index of the
// instruction that steps the count. The rest of the function keeps running every frame.
struct FrameCount {
    ScriptFunction script;
    u32 pc;
};

constexpr std::array FrameCounts{
    // ep11_com_a.lua: holds the camera on a target for a number of seconds.
    FrameCount{{1938, 1945, 13}, 8},
    // sm91.lua: two holds of the camera on a target, 60 frames each.
    FrameCount{{109, 116, 18}, 16},
    FrameCount{{149, 154, 14}, 12},
    // ep90_a.lua, ep90_header.lua and ep91_a.lua: how long the camera stick has moved while the
    // camera holds a target, which lets go of it after 10 frames.
    FrameCount{{239, 282, 84}, 42},
    FrameCount{{914, 966, 120}, 61},
    FrameCount{{173, 225, 120}, 61},
    // sm01_b.lua, sm01_c.lua and sm01_d.lua: the 300 frames to the enemies' next attack.
    FrameCount{{125, 801, 1086}, 515},
    FrameCount{{206, 1291, 1792}, 367},
    FrameCount{{118, 472, 557}, 369},
    // cm11.lua and sm07_com_a.lua: the caution meter that rises while Kat is in a bomb's sensor and
    // falls while she is out of it, by a speed a frame.
    FrameCount{{970, 1160, 184}, 31},
    FrameCount{{970, 1160, 184}, 54},
    FrameCount{{677, 865, 155}, 51},
    FrameCount{{677, 865, 155}, 72},
    // sm40_a.lua: the 20 frames out of range before the dog stops following.
    FrameCount{{694, 730, 62}, 42},
    // sm41_b.lua: the frames before the markers on the last boxes appear.
    FrameCount{{156, 457, 516}, 294},
    // sm44_c2.lua: the frames Kat stays near the father, up to FOLLOW_CLEAR_TIME.
    FrameCount{{148, 456, 472}, 212},
    // ep12_u.lua: the 600 frames Kat can stay in two or more of a moving wall's four sensors before
    // the walls crush her, and the 5 frames out of them that start the 600 again.
    FrameCount{{984, 1029, 99}, 66},
    FrameCount{{984, 1029, 99}, 77},
    // ep10_e.lua: the 30 frames between the shots of a cannon that shells Kat.
    FrameCount{{1398, 1511, 155}, 146},
    // sm19_b.lua: the 300 frames between the cries Kat hears within CRYING_DISTANCE.
    FrameCount{{131, 1002, 1107}, 632},
    // ep07_j.lua: the frames between the timed captions of a fight, and the 900 between its hints.
    FrameCount{{197, 310, 155}, 77},
    FrameCount{{197, 310, 155}, 85},
    // sm40_c.lua: the seconds, 30 frames each, before a photo hint shows and between its repeats.
    FrameCount{{1040, 1079, 51}, 38},
};

// The script functions whose passes each stand for a 30 fps frame, where a held count would not do.
// Their waits last until a frame that completes a 30 fps frame.
constexpr std::array WholeFrameFunctions{
    // sm33_c.lua: the frames Kat stays 15 m or more from the girl, out of sight. A caption comes
    // when the count equals 150 and a restart when it equals 300; a held count would repeat them.
    ScriptFunction{219, 277, 90},
    // dm04_f.lua: while Kat stands on a damaging floor, each pass takes a 30th of FLOOR_DAMAGE_RATE
    // times her full life.
    ScriptFunction{529, 562, 43},
    // HeaderCommon.lua, the main task of a mission part's sandbox, which starts the Ingame task.
    // The patches hold EventCommon.lua's task, which starts the NPCs, to whole frames. Held alike,
    // Ingame comes after the NPCs, as at 30 fps; ahead of them, Episode 7 never finishes loading.
    ScriptFunction{62, 152, 150},
};

// cage_controller.lua, Cage._move: each pass of its loop moves the cage one 30 fps frame's step
// with setTransform, whose call returns to the first instruction, and ends in a wait, whose call
// returns to the second.
constexpr ScriptFunction CageMove{1261, 1459, 339};
constexpr u64 CageStepSet = 117;
constexpr u64 CageStepEnd = 148;

// ep07_e.lua, the task that leads Raven along the race's path. One pass measures her speed, as 30
// times the way she came since the pass before, and the task sets each of her spurts as a multiple
// of it. The call that measures the way returns to the instruction.
constexpr ScriptFunction RaceTask{468, 668, 398};
constexpr u64 RaceWayMeasured = 303;

// VectorGetLength, the native under the scripts' Vector.Length.
constexpr Hooks::Entry VectorGetLength{0x853180, 6, Hooks::FramePrologueR14};

// The native setTransform, whose first argument is a game object's userdata.
constexpr Hooks::Entry SetTransform{0x16c9e20, 6, Hooks::FramePrologue};
constexpr u64 FirstArgument = 0x10;
constexpr u64 UserdataObject = 0x30;

// A game object's local position, and its flags with the bit for a changed transform.
constexpr u64 LocalPosition = 0x2a0;
constexpr u64 TransformFlags = 0x328;
constexpr u8 TransformChanged = 1;

// Lua 5.2 instructions: the opcode, the operands B and C with their flag of a constant, and the
// jump offset.
constexpr u32 OpcodeMask = 0x3f;
constexpr u32 OpMove = 0;
constexpr u32 OpAdd = 13;
constexpr u32 OpSub = 14;
constexpr u32 OpJump = 23;
constexpr u32 OpForLoop = 32;
constexpr u32 OperandBShift = 23;
constexpr u32 OperandCShift = 14;
constexpr u32 OperandCMask = 0x1ff;
constexpr u32 OperandConstant = 0x100;
constexpr u32 JumpOffsetMask = 0xffffc000;

// lua_State: its stack's top and its current call. A call: the function, the call before it, its
// status with the bit of a Lua function, and a Lua function's next instruction. A Lua closure: its
// function.
constexpr u64 StateTop = 0x10;
constexpr u64 StateCall = 0x20;
constexpr u64 CallPrevious = 0x10;
constexpr u64 CallStatus = 0x22;
constexpr u8 CallIsLua = 1;
constexpr u64 CallNextInstruction = 0x38;
constexpr u64 ClosureFunction = 0x18;

// _waitSandbox2, the native under the script function wait: xor esi, esi; xor edx, edx;
// lea rcx, [continuation]; jmp lua_yieldk. These bytes are the frame rate patches'.
constexpr Hooks::Entry WaitNative{
    0x15d4350, 11, {0x31, 0xf6, 0x31, 0xd2, 0x48, 0x8d, 0x0d, 0x35, 0x32, 0xec, 0xfe}};
constexpr VAddr WaitContinuation = 0x497590;
constexpr VAddr LuaYield = 0x78b430;
constexpr size_t WaitStubBytes = 160;

// The continuation holds a waiting function to whole frames when its first line, last line and
// instruction count, as (first << 24 | last) << 16 | count, are in the patches' sorted list of
// ListedCount keys: mov r8d, 0x1c4 and lea r10, [list] set up its search.
constexpr Hooks::Entry ListedCountLoad{0x4975ee, 6, {0x41, 0xb8, 0xc4, 0x01, 0x00, 0x00}};
constexpr Hooks::Entry ListedLoad{0x497604, 7, {0x4c, 0x8d, 0x15, 0x55, 0xf1, 0xff, 0xff}};
constexpr VAddr ListedFunctions = 0x496760;
constexpr u32 ListedCount = 0x1c4;

// What OnWait returns for a function that runs its next pass in this game frame.
constexpr u32 NextPass = 2;

// The game's count of frames.
constexpr VAddr GameFrames = 0x1f302e4;

// A loaded function with a frame count, a cage's steps or whole frames. For a count: the
// instruction that steps it, as the script has it and with the count held; null for the others.
struct Stepped {
    std::atomic<u64> function;
    u32* instruction;
    u32 counting;
    u32 held;
    bool whole_frames;
};

using Position = std::array<float, 4>;

// A cage on its way, by the coroutine that moves it: the game object and its vtable, the positions
// before and after its last step, the game frame of that step, and whether the object is between
// the two.
struct CageRide {
    u64 coroutine;
    VAddr object;
    VAddr type;
    Position from;
    Position to;
    u32 frame;
    bool moving;
};

VAddr g_base = 0;
std::mutex g_mutex;
// Under g_mutex.
std::vector<Loaded> g_loaded;
bool g_counts_hooked = false;
bool g_frame_share = false;
bool g_skip_countdown = false;
// Grown under g_mutex; the hooks read them without it.
std::atomic<u32> g_stepped_count{0};
GrowableTable<Stepped, 16> g_stepped;
GrowableTable<CageRide, 16> g_rides;

// The stepped function's entry, or null.
Stepped* FindStepped(u64 function) {
    for (u32 i = 0; i < g_stepped.Size(); i++) {
        if (g_stepped[i].function.load(std::memory_order_relaxed) == function) {
            return &g_stepped[i];
        }
    }
    return nullptr;
}

// The ride of coroutine, else when take is set a ride not moving, made when there is none.
CageRide* FindRide(u64 coroutine, bool take) {
    for (u32 i = 0; i < g_rides.Size(); i++) {
        if (g_rides[i].coroutine == coroutine) {
            return &g_rides[i];
        }
    }
    if (!take) {
        return nullptr;
    }
    for (u32 i = 0; i < g_rides.Size(); i++) {
        if (!g_rides[i].moving) {
            return &g_rides[i];
        }
    }
    std::scoped_lock lock{g_mutex};
    const u32 ride = g_rides.Size();
    g_rides.Grow(ride + 1);
    return &g_rides[ride];
}

// A coroutine's passes of its function in a game frame, below 30 fps.
struct Passes {
    u64 coroutine;
    u32 frame;
    u32 count;
};

// Whether the frame rate is below 30 fps, where a frame that completes two 30 fps frames runs two
// passes of each stepped or held function, each of one 30 fps frame.
bool g_two_steps = false;
std::array<Passes, 64> g_passes{};

// In 30 fps frames, the length of the last frame, and the time the characters moved between the
// last two passes of a function held to whole frames, as its script sees them. A frame's move shows
// only after the scripts of the next frame.
float g_last_frame = 1.0f;
float g_moved_frames = 1.0f;

// What names a loaded function.
ScriptFunction Identify(u64 function) {
    return {Load<u32>(function + FirstLine), Load<u32>(function + LastLine),
            Load<u32>(function + CodeSize)};
}

bool IsString(u64 constant, std::string_view text) {
    if ((Load<u32>(constant + ConstantType) & TypeMask) != StringType) {
        return false;
    }
    const u64 string = Load<u64>(constant);
    return Load<u64>(string + StringLength) == text.size() &&
           std::memcmp(reinterpret_cast<const void*>(string + StringCharacters), text.data(),
                       text.size()) == 0;
}

// The one number constant of the function that equals the timer's step, when the function also
// holds the timer's name.
double* StepConstant(u64 function, const Timer& timer) {
    const u64 constants = Load<u64>(function + Constants);
    const u32 count = Load<u32>(function + ConstantCount);
    double* found = nullptr;
    bool named = false;
    for (u32 i = 0; i < count; i++) {
        const u64 constant = constants + i * ConstantBytes;
        if (IsString(constant, timer.name)) {
            named = true;
        } else if (Load<u32>(constant + ConstantType) == NumberType &&
                   Load<double>(constant) == timer.step) {
            if (found != nullptr) {
                return nullptr;
            }
            found = reinterpret_cast<double*>(constant);
        }
    }
    return named ? found : nullptr;
}

bool IsNumber(u64 constant, double value) {
    return Load<u32>(constant + ConstantType) == NumberType && Load<double>(constant) == value;
}

// The instruction that leaves a count where it is: a for loop's jump back without its step, an
// addition of 1 made an addition of the function's constant 0, or an addition of a register made
// a copy of the count. Returns 0 for any other.
u32 HeldInstruction(u64 function, u32 instruction) {
    const u32 opcode = instruction & OpcodeMask;
    if (opcode == OpForLoop) {
        return OpJump | (instruction & JumpOffsetMask);
    }
    if (opcode != OpAdd && opcode != OpSub) {
        return 0;
    }
    const u32 operand = (instruction >> OperandCShift) & OperandCMask;
    if ((operand & OperandConstant) == 0) {
        if (((instruction >> OperandBShift) & OperandConstant) != 0) {
            return 0;
        }
        return OpMove | (instruction & ~(OpcodeMask | (OperandCMask << OperandCShift)));
    }
    const u64 constants = Load<u64>(function + Constants);
    const u32 count = std::min(Load<u32>(function + ConstantCount), OperandConstant);
    const u32 one = operand & ~OperandConstant;
    if (one >= count || !IsNumber(constants + one * ConstantBytes, 1.0)) {
        return 0;
    }
    for (u32 i = 0; i < count; i++) {
        if (IsNumber(constants + i * ConstantBytes, 0.0)) {
            return (instruction & ~(OperandCMask << OperandCShift)) |
                   ((OperandConstant | i) << OperandCShift);
        }
    }
    return 0;
}

void AddStepped(u64 function, u32* instruction, u32 counting, u32 held, bool whole_frames) {
    std::scoped_lock lock{g_mutex};
    Stepped* stepped = FindStepped(0);
    if (stepped == nullptr) {
        const u32 entry = g_stepped.Size();
        g_stepped.Grow(entry + 1);
        stepped = &g_stepped[entry];
    }
    stepped->instruction = instruction;
    stepped->counting = counting;
    stepped->held = held;
    stepped->whole_frames = whole_frames;
    stepped->function.store(function, std::memory_order_relaxed);
    g_stepped_count.fetch_add(1, std::memory_order_relaxed);
}

void AddFrameCount(u64 function, const ScriptFunction& named) {
    if (named == CageMove) {
        AddStepped(function, nullptr, 0, 0, false);
        return;
    }
    for (const ScriptFunction& whole : WholeFrameFunctions) {
        if (whole == named) {
            AddStepped(function, nullptr, 0, 0, true);
            return;
        }
    }
    for (const FrameCount& count : FrameCounts) {
        if (count.script != named) {
            continue;
        }
        u32* const code = Load<u32*>(function + Code);
        const u32 held = HeldInstruction(function, code[count.pc]);
        if (held != 0) {
            AddStepped(function, code + count.pc, code[count.pc], held, false);
        }
    }
}

void EndGhostWait(u64 script) {
    if (Load<u32>(script + FunctionCount) <= GhostRemovalIndex) {
        return;
    }
    const u64 removal = Load<u64>(Load<u64>(script + Functions) + GhostRemovalIndex * sizeof(u64));
    u32* const code = Load<u32*>(removal + Code);
    if (Identify(removal) != GhostRemoval ||
        !std::ranges::all_of(GhostWait, [code](const Rewrite& rewrite) {
            return code[rewrite.pc] == rewrite.script;
        })) {
        return;
    }
    const u64 constants = Load<u64>(script + Constants);
    for (u32 i = 0; i < Load<u32>(script + ConstantCount); i++) {
        const u64 constant = constants + i * ConstantBytes;
        if (!IsString(constant, GhostScriptEnds)) {
            continue;
        }
        std::memcpy(Load<u8*>(removal + Constants) + GhostMessageConstant * ConstantBytes,
                    reinterpret_cast<const void*>(constant), ConstantBytes);
        for (const Rewrite& rewrite : GhostWait) {
            code[rewrite.pc] = rewrite.rewritten;
        }
        return;
    }
}

void PS4_SYSV_ABI OnLoaded(u32, const Hooks::Arguments* arguments, u64) {
    const u64 function = arguments->rsi;
    const ScriptFunction named = Identify(function);
    if (named == GhostScript) {
        EndGhostWait(function);
    }
    if (g_counts_hooked) {
        AddFrameCount(function, named);
    }
    for (const Timer& timer : Timers) {
        if (timer.script != named) {
            continue;
        }
        double* const constant = StepConstant(function, timer);
        if (constant == nullptr) {
            continue;
        }
        std::scoped_lock lock{g_mutex};
        const auto free = std::ranges::find(g_loaded, u64{0}, &Loaded::function);
        if (free != g_loaded.end()) {
            *free = {function, constant, timer.step};
        } else {
            g_loaded.push_back({function, constant, timer.step});
        }
    }
    if (g_skip_countdown) {
        for (const Timer& wait : CountdownWaits) {
            double* const seconds = wait.script == named ? StepConstant(function, wait) : nullptr;
            if (seconds != nullptr) {
                *seconds = 0.0;
            }
        }
    }
}

void PS4_SYSV_ABI OnFree(u32, const Hooks::Registers* registers, u64) {
    std::scoped_lock lock{g_mutex};
    // A function can hold several timers' steps (ep06_e's four rates): each would be written
    // after the function's memory is freed.
    for (Loaded& loaded : g_loaded) {
        if (loaded.function == registers->rsi) {
            loaded = {};
        }
    }
    for (u32 i = 0; i < g_stepped.Size(); i++) {
        Stepped& stepped = g_stepped[i];
        if (stepped.function.load(std::memory_order_relaxed) == registers->rsi) {
            stepped.function.store(0, std::memory_order_relaxed);
            g_stepped_count.fetch_sub(1, std::memory_order_relaxed);
        }
    }
}

u32 GameFrame() {
    return Load<u32>(g_base + GameFrames - Hooks::CodeBase);
}

bool IsWholeFrame() {
    return (Load<u8>(g_base + WholeFrame - Hooks::CodeBase) & 1) != 0;
}

// The call of the script function that waits or measures a vector: such a native runs under a
// script function of its own. Returns 0 if a native asks for it.
u64 ScriptCall(u64 state) {
    const u64 wrapper = Load<u64>(Load<u64>(state + StateCall) + CallPrevious);
    const u64 caller = wrapper != 0 ? Load<u64>(wrapper + CallPrevious) : 0;
    return caller != 0 && (Load<u8>(caller + CallStatus) & CallIsLua) != 0 ? caller : 0;
}

u64 CalledFunction(u64 call) {
    return Load<u64>(Load<u64>(Load<u64>(call)) + ClosureFunction);
}

u64 NextInstruction(u64 call, u64 function) {
    return (Load<u64>(call + CallNextInstruction) - Load<u64>(function + Code)) / sizeof(u32);
}

// After each start of the countdown: a challenge's goes on from "Start".
void PS4_SYSV_ABI OnCountDownStart(u32, const Hooks::Arguments* arguments, u64) {
    const u64 caller = ScriptCall(arguments->rdi);
    if (caller == 0 || Identify(CalledFunction(caller)) != ChallengeStart) {
        return;
    }
    const VAddr countdown =
        Load<VAddr>(Load<VAddr>(g_base + CountdownHolder - Hooks::CodeBase) + HeldCountdown);
    const u64 clip = Load<u64>(countdown + CountdownClip);
    // The game leaves a countdown that still plays alone.
    if (clip == 0 || Load<u32>(countdown + CountdownPlays) != PlaysStart ||
        Load<u32>(countdown + CountdownFrames) != 0) {
        return;
    }
    using PlayFunction =
        bool PS4_SYSV_ABI (*)(float speed, float start, u64 clip, u32 node, u32 animation);
    MenuKit::Call<PlayFunction>(MenuKit::Play)(1.0f / 30.0f, StartShown, clip,
                                               Load<u32>(countdown + CountdownNode),
                                               Load<u32>(countdown + CountdownAnimation));
    *reinterpret_cast<u32*>(countdown + CountdownFrames) = StartSound;
}

void WritePosition(VAddr object, const Position& position) {
    std::memcpy(reinterpret_cast<void*>(object + LocalPosition), position.data(), sizeof(position));
    *reinterpret_cast<u8*>(object + TransformFlags) |= TransformChanged;
}

// Before a cage's step: notes the object and the position the step starts from.
void PS4_SYSV_ABI OnSetTransform(u32, const Hooks::Registers* registers, u64) {
    if (g_stepped_count.load(std::memory_order_relaxed) == 0) {
        return;
    }
    const u64 state = registers->rdi;
    const u64 native = Load<u64>(state + StateCall);
    const u64 caller = Load<u64>(native + CallPrevious);
    if (caller == 0 || (Load<u8>(caller + CallStatus) & CallIsLua) == 0) {
        return;
    }
    const u64 function = Load<u64>(Load<u64>(Load<u64>(caller)) + ClosureFunction);
    bool is_cage = false;
    for (u32 i = 0; i < g_stepped.Size(); i++) {
        const Stepped& stepped = g_stepped[i];
        is_cage |= stepped.instruction == nullptr && !stepped.whole_frames &&
                   stepped.function.load(std::memory_order_relaxed) == function;
    }
    if (!is_cage || NextInstruction(caller, function) != CageStepSet) {
        return;
    }
    CageRide* const ride = FindRide(state, true);
    const u64 userdata = Load<u64>(Load<u64>(native) + FirstArgument);
    const VAddr object = Load<VAddr>(userdata + UserdataObject);
    *ride = {.coroutine = state,
             .object = object,
             .type = Load<VAddr>(object),
             .from = Load<Position>(object + LocalPosition)};
}

// After each length of a vector: the way Raven came becomes that of one 30 fps frame.
void PS4_SYSV_ABI OnVectorLength(u32, const Hooks::Arguments* arguments, u64) {
    const u64 state = arguments->rdi;
    const u64 caller = ScriptCall(state);
    if (caller == 0) {
        return;
    }
    const u64 function = CalledFunction(caller);
    if (Identify(function) != RaceTask || NextInstruction(caller, function) != RaceWayMeasured) {
        return;
    }
    double* const length = reinterpret_cast<double*>(Load<u64>(state + StateTop) - ConstantBytes);
    *length /= g_moved_frames;
}

// A cage's script resumes on a whole frame: its next step starts from the position of its last.
void PS4_SYSV_ABI OnCageResume(u64 state) {
    CageRide* const ride = FindRide(state, false);
    if (ride != nullptr && ride->moving) {
        WritePosition(ride->object, ride->to);
        ride->moving = false;
    }
}

// Runs at each call of the wait native from a Lua function. Returns 1 when the script waits for a
// whole frame.
u32 HoldWait(u64 state, u64 caller, u64 function) {
    for (u32 i = 0; i < g_stepped.Size(); i++) {
        Stepped& stepped = g_stepped[i];
        if (stepped.function.load(std::memory_order_relaxed) != function) {
            continue;
        }
        std::scoped_lock lock{g_mutex};
        if (stepped.function.load(std::memory_order_relaxed) != function) {
            return 0;
        }
        if (stepped.whole_frames) {
            return 1;
        }
        if (stepped.instruction == nullptr) {
            if (NextInstruction(caller, function) != CageStepEnd) {
                return 0;
            }
            CageRide* const ride = FindRide(state, false);
            if (ride != nullptr) {
                ride->to = Load<Position>(ride->object + LocalPosition);
                ride->frame = GameFrame();
                ride->moving = true;
            }
            return 1;
        }
        *stepped.instruction = IsWholeFrame() ? stepped.counting : stepped.held;
    }
    return 0;
}

bool IsStepped(u64 function) {
    return FindStepped(function) != nullptr;
}

// Whether the patches' wait holds the function to whole frames.
bool IsListed(u64 function) {
    const ScriptFunction named = Identify(function);
    const u64 key = (((u64{named.first_line} << 24) | named.last_line) << 16) | named.code_size;
    const auto* const list =
        reinterpret_cast<const u64*>(g_base + ListedFunctions - Hooks::CodeBase);
    return std::binary_search(list, list + ListedCount, key);
}

// Whether the coroutine runs its function's next pass now: the game frame runs a pass for each
// 30 fps frame it completes.
bool AnotherPass(u64 state) {
    const u32 completed = Load<u32>(g_base + CompletedFrames - Hooks::CodeBase);
    if (completed < 2) {
        return false;
    }
    const u32 frame = GameFrame();
    std::scoped_lock lock{g_mutex};
    Passes* earlier = nullptr;
    for (Passes& passes : g_passes) {
        if (passes.frame == frame && passes.coroutine == state) {
            return ++passes.count < completed;
        }
        if (passes.frame != frame) {
            earlier = &passes;
        }
    }
    if (earlier == nullptr) {
        return false;
    }
    *earlier = {state, frame, 1};
    return true;
}

// Runs at each call of the wait native. Returns 1 when the script waits for a whole frame, and
// NextPass when it runs its next pass now.
u32 PS4_SYSV_ABI OnWait(u64 state) {
    const bool stepping = g_stepped_count.load(std::memory_order_relaxed) != 0;
    if (!stepping && !g_two_steps) {
        return 0;
    }
    const u64 caller = ScriptCall(state);
    if (caller == 0) {
        return 0;
    }
    const u64 function = CalledFunction(caller);
    const u32 hold = stepping ? HoldWait(state, caller, function) : 0;
    if (!g_two_steps) {
        return hold;
    }
    const bool stepped = IsStepped(function);
    if (!stepped && !IsListed(function)) {
        return hold;
    }
    if (AnotherPass(state)) {
        return NextPass;
    }
    // A stepped function resumes through the hook's continuation, which returns one 30 fps frame.
    return stepped ? 1 : hold;
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    g_base = module_base;
    // At the game's own 30 fps the timers keep their stock steps.
    g_frame_share = Settings::Get().game.frame_rate != 30;
    if (GamePatches::IsEnabled(GamePatches::SkipCountdownPatch)) {
        g_skip_countdown = Hooks::Hooked(
            Hooks::ObserveReturn(module_base, CountDownStart, c, capacity, &OnCountDownStart, 0));
        if (!g_skip_countdown) {
            LOG_ERROR(Render_Vulkan, "GR2port: the countdown is not the expected code");
        }
    }
    const Hooks::Result loaded =
        Hooks::ObserveReturn(module_base, LoadFunction, c, capacity, &OnLoaded, 0);
    if (!Hooks::Hooked(loaded)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the script loader is not the expected code");
        return;
    }
    const Hooks::Result freed =
        Hooks::ObserveEntry(module_base, FreeFunction, c, capacity, &OnFree, 0);
    if (!Hooks::Hooked(freed)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the script release is not the expected code");
    }
}

void InstallFrameCounts(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    if (!Hooks::Holds(module_base, WaitNative)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the scripts' wait is not the expected code");
        return;
    }
    if (capacity - c.getSize() < WaitStubBytes + 3 * Hooks::MaxStubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the scripts' wait hook");
        return;
    }
    const auto code = [module_base](VAddr address) { return Hooks::Code(module_base, address); };

    // A cage's wait and a held function's yield to a continuation of the hook's own, which yields
    // again until a whole frame and returns through the game's. A frame's second pass returns at
    // once. Below 30 fps both return one 30 fps frame.
    if (Settings::Get().game.frame_rate < 30) {
        g_two_steps =
            Hooks::Holds(module_base, ListedCountLoad) && Hooks::Holds(module_base, ListedLoad);
        if (!g_two_steps) {
            LOG_ERROR(Render_Vulkan, "GR2port: the scripts' list of whole frames is not the "
                                     "expected code");
        }
    }
    const void* stub = c.getCurr();
    Xbyak::Label hold;
    Xbyak::Label resume;
    Xbyak::Label next_pass;
    Xbyak::Label one_frame;
    c.push(rdi);
    c.mov(rax, reinterpret_cast<u64>(&OnWait));
    c.call(rax);
    c.pop(rdi);
    c.cmp(eax, NextPass);
    c.je(next_pass);
    c.test(eax, eax);
    c.jnz(hold);
    c.xor_(esi, esi);
    c.xor_(edx, edx);
    c.lea(rcx, ptr[rip + code(WaitContinuation)]);
    c.jmp(code(LuaYield));
    c.L(hold);
    c.xor_(esi, esi);
    c.xor_(edx, edx);
    c.lea(rcx, ptr[rip + resume]);
    c.jmp(code(LuaYield));
    c.L(resume);
    c.test(byte[rip + code(WholeFrame)], 1);
    c.jz(hold);
    c.L(next_pass);
    c.push(rdi);
    c.mov(rax, reinterpret_cast<u64>(&OnCageResume));
    c.call(rax);
    c.pop(rdi);
    if (g_two_steps) {
        // The wait returns one number, as the patches' continuation does: the value pushed at the
        // stack's top.
        c.mov(rax, qword[rdi + StateTop]);
        c.vmovsd(xmm0, qword[rip + one_frame]);
        c.vmovsd(qword[rax], xmm0);
        c.mov(dword[rax + ConstantType], NumberType);
        c.add(rax, ConstantBytes);
        c.mov(qword[rdi + StateTop], rax);
        c.mov(eax, 1);
        c.ret();
        c.align(8);
        c.L(one_frame);
        c.dq(std::bit_cast<u64>(1.0));
    } else {
        c.jmp(code(WaitContinuation));
    }
    if (Hooks::Replace(module_base, WaitNative, c, capacity, stub) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the scripts' wait hook did not go in");
        return;
    }
    if (!Hooks::Hooked(
            Hooks::ObserveEntry(module_base, SetTransform, c, capacity, &OnSetTransform, 0))) {
        LOG_ERROR(Render_Vulkan, "GR2port: the scripts' setTransform is not the expected code");
        return;
    }
    if (!Hooks::Hooked(
            Hooks::ObserveReturn(module_base, VectorGetLength, c, capacity, &OnVectorLength, 0))) {
        LOG_ERROR(Render_Vulkan, "GR2port: the scripts' vector length is not the expected code");
        return;
    }
    g_counts_hooked = true;
}

void AfterScripts() {
    if (!g_counts_hooked) {
        return;
    }
    const bool whole = IsWholeFrame();
    g_moved_frames = (whole ? 0.0f : g_moved_frames) + g_last_frame;
    g_last_frame = Load<float>(g_base + FrameShare - Hooks::CodeBase);
    const u32 frame = GameFrame();
    const float share = Load<float>(g_base + FramePhase - Hooks::CodeBase);
    for (u32 i = 0; i < g_rides.Size(); i++) {
        CageRide& ride = g_rides[i];
        if (!ride.moving) {
            continue;
        }
        if (Load<VAddr>(ride.object) != ride.type) {
            ride = {};
            continue;
        }
        // A whole frame resumes every running ride, so this one's script has stopped.
        if (whole && ride.frame != frame) {
            WritePosition(ride.object, ride.to);
            ride.moving = false;
            continue;
        }
        Position position = ride.to;
        for (size_t i = 0; i < 3; i++) {
            position[i] = ride.from[i] + (ride.to[i] - ride.from[i]) * share;
        }
        WritePosition(ride.object, position);
    }
}

void OnFrame() {
    if (g_base == 0 || !g_frame_share) {
        return;
    }
    const double frames = Load<float>(g_base + FrameShare - Hooks::CodeBase);
    std::scoped_lock lock{g_mutex};
    for (const Loaded& loaded : g_loaded) {
        if (loaded.function != 0) {
            *loaded.constant = loaded.step * frames;
        }
    }
}

} // namespace Gr2Port::ScriptTimers
