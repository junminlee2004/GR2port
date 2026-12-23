// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>

#include "common/types.h"

namespace Xbyak {
class CodeGenerator;
struct Reg64;
} // namespace Xbyak

// Observers and replacements of functions of the Gravity Rush 2 executable. A hooked entry jumps to
// a stub, which c writes within capacity bytes of its buffer, in reach of a rel32 jump. An observed
// function still runs; a replaced one runs a native function or returns at once.
namespace Gr2Port::Hooks {

/// GoldHEN patch addresses put the executable's first byte at this address.
inline constexpr VAddr CodeBase = 0x400000;

/// The executable's bytes at a GoldHEN address, with the executable loaded at module_base.
inline const u8* Code(VAddr module_base, VAddr address) {
    return reinterpret_cast<const u8*>(module_base + address - CodeBase);
}

/// A function entry: its GoldHEN address and the instructions that cover its first 5 bytes,
/// which address nothing relative to rip.
struct Entry {
    u64 address;
    u8 size;
    std::array<u8, 11> bytes;
};

/// The most bytes of the stub area one hook takes: its longest stub and trampoline.
inline constexpr size_t MaxStubBytes = 192;

/// push rbp; mov rbp, rsp; push r15.
inline constexpr std::array<u8, 11> FramePrologue{0x55, 0x48, 0x89, 0xe5, 0x41, 0x57};
/// push rbp; mov rbp, rsp; push r14.
inline constexpr std::array<u8, 11> FramePrologueR14{0x55, 0x48, 0x89, 0xe5, 0x41, 0x56};

/// The registers at the entry of a hooked call, from the lowest stack address up: the low 64
/// bits of xmm0, the caller-saved general registers, then the call's return address.
struct Registers {
    u64 xmm0;
    u64 r11;
    u64 r10;
    u64 rax;
    u64 r9;
    u64 r8;
    u64 rcx;
    u64 rdx;
    u64 rsi;
    u64 rdi;
    u64 ret;
};

/// The argument registers of a hooked call, from the lowest stack address up.
struct Arguments {
    u64 r9;
    u64 r8;
    u64 rcx;
    u64 rdx;
    u64 rsi;
    u64 rdi;
};

/// Runs before a hooked function, with the frame pointer of its caller.
using EntryObserver = void PS4_SYSV_ABI (*)(u32 id, const Registers* registers, u64 frame_pointer);

/// Runs after a hooked function returns, with the arguments it was called with and its result.
using ReturnObserver = void PS4_SYSV_ABI (*)(u32 id, const Arguments* arguments, u64 result);

enum class Result {
    Hooked,
    // Hooked ahead of an earlier hook.
    Chained,
    // The entry holds neither the expected instructions nor a jump.
    Mismatch,
    NoRoom,
};

/// Whether a hook went in, on its own or ahead of an earlier one.
inline bool Hooked(Result result) {
    return result == Result::Hooked || result == Result::Chained;
}

/// Writes to c the load of the calling thread's block of the game's thread data into block: what
/// the game's code reads at fs:[0].
void ThreadBlock(Xbyak::CodeGenerator& c, const Xbyak::Reg64& block);

/// The stack bytes of each vector register between SaveRegisters and RestoreRegisters: register i
/// is at [rsp + i * SavedVectorBytes].
inline constexpr u32 SavedVectorBytes = 32;

/// Writes code that steps over the red zone, saves the flags, rax, rcx, rdx, rsi, rdi, r8 to r11,
/// rbp and the 16 vector registers, and leaves the stack aligned for a call.
void SaveRegisters(Xbyak::CodeGenerator& c);

/// Writes code that puts back what SaveRegisters saved.
void RestoreRegisters(Xbyak::CodeGenerator& c);

/// Whether the function at entry holds the instructions the entry expects.
bool Holds(VAddr module_base, const Entry& entry);

/// Calls observer(id, ...) at each call of the function at entry, before it runs. The observer
/// sees every general register as the caller left it.
Result ObserveEntry(VAddr module_base, const Entry& entry, Xbyak::CodeGenerator& c, size_t capacity,
                    EntryObserver observer, u32 id);

/// Calls observer(id, ...) when each call of the function at entry returns. The function takes
/// its arguments in registers and in at most StackArguments stack slots, and returns in rax and
/// rdx; the observer leaves both as the function returned them.
Result ObserveReturn(VAddr module_base, const Entry& entry, Xbyak::CodeGenerator& c,
                     size_t capacity, ReturnObserver observer, u32 id);

inline constexpr u32 StackArguments = 2;

/// Makes each call of the function at entry run target in its place, with every register as the
/// caller left it. With original, c also gets a trampoline that runs the function's own code, and
/// original receives its address. The entry must hold the instructions the entry expects.
Result Replace(VAddr module_base, const Entry& entry, Xbyak::CodeGenerator& c, size_t capacity,
               const void* target, const void** original = nullptr);

/// Replace for a function of type Function: original gets the function's own code. False when
/// the hook did not go in.
template <typename Function>
bool Replace(VAddr module_base, const Entry& entry, Xbyak::CodeGenerator& c, size_t capacity,
             Function target, Function& original) {
    const void* trampoline = nullptr;
    if (Replace(module_base, entry, c, capacity, reinterpret_cast<const void*>(target),
                &trampoline) != Result::Hooked) {
        return false;
    }
    original = reinterpret_cast<Function>(const_cast<void*>(trampoline));
    return true;
}

/// Makes the function at entry return at once, so its own code no longer runs. The entry must
/// hold the instructions the entry expects.
Result Return(VAddr module_base, const Entry& entry);

/// Any thread, while the game runs: makes the function at entry return at once or run its own code
/// again, by writing its first byte. The other bytes must be the ones the entry expects.
Result SetReturning(VAddr module_base, const Entry& entry, bool returning);

} // namespace Gr2Port::Hooks
