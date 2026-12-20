// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>
#include <bit>
#include <cstddef>

#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/effect_emitter.h"
#include "graphics/gr2port/hooks.h"

namespace Gr2Port::EffectEmitter {

namespace {

// FUN_00768940, in the loop over an effect's draw nodes: mov rax, [rax + 0x10] and
// mov cl, [rax + 0x71] read the effect's emitter, with the effect at [rsp + 0x70].
constexpr Hooks::Entry Emitter{0x768d54, 7, {0x48, 0x8b, 0x40, 0x10, 0x8a, 0x48, 0x71}};
constexpr VAddr EmitterNext = 0x768d5b;
constexpr s32 EffectSlot = 0x70;
// The loop's next draw node. The item count rises only after an item is whole, so the next item
// writes over the skipped one's part of an item.
constexpr VAddr NextNode = 0x768c86;

// The stub and what it keeps take 132 bytes, after up to 15 bytes of alignment.
constexpr size_t StubBytes = 160;

// FUN_007668b0, in the loop over the queue of effects to spawn, with the emitter in rax, its flags
// in r10b and the manager in r13: and dl, 0x18 tests the flags, then the loop loads the emitter's
// record number and the records and adds that record to the frame's new effects.
constexpr Hooks::Entry SpawnFlags{0x76695a, 6, {0x44, 0x88, 0xd2, 0x80, 0xe2, 0x18}};
// jne SpawnRefused; mov rdi, [rbp - 0x40]; mov r8d, [rax + 0x68]: the stub runs them in place.
constexpr Hooks::Entry SpawnLoads{
    0x766960, 10, {0x75, 0x6e, 0x48, 0x8b, 0x7d, 0xc0, 0x44, 0x8b, 0x40, 0x68}};
constexpr VAddr SpawnRecords = 0x76696a;
// The game's own refusal of a queued effect: it logs the effect and takes the next.
constexpr VAddr SpawnRefused = 0x7669d0;
constexpr u32 RecordBytes = 0xb40;
// The stub and what it keeps take under 145 bytes, after up to 15 bytes of alignment.
constexpr size_t SpawnStubBytes = 160;

// The game step's time in seconds, a float, and the frames per second the effects are made for.
constexpr VAddr StepTime = 0x1efb104;
constexpr float GameRate = 30.0f;

// FUN_00776150, an emitter that the CPU steps, when it spawns by the distance it moved: vminss
// xmm0, xmm3, xmm0 limits the distance, in emitter sizes in xmm0, to the 1 in xmm3 and vmulss
// xmm0, xmm8, xmm0 makes it a count of particles. xmm3 is written before it is read again.
constexpr Hooks::Entry DistanceLimit{0x77631c, 8, {0xc5, 0xe2, 0x5d, 0xc0, 0xc5, 0xba, 0x59, 0xc0}};
constexpr VAddr DistanceLimitNext = 0x776324;
constexpr size_t DistanceStubBytes = 48;

// What the stub keeps of the skipped items: their number, and the last one's effect with the
// effect's first words at that moment. The upper half of the second word is the effect's state,
// which the main thread sets to 2 when it ends the effect.
struct Skips {
    u32 count;
    u32 reported;
    u64 effect;
    u64 words[4];
};
Skips* g_skips = nullptr;

// What the stub keeps of the refused spawns: their number, and the last one's emitter, record
// number, and that record's definition and emitter.
struct Refusals {
    u32 count;
    u32 reported;
    u64 emitter;
    u64 record;
    u64 definition;
    u64 owner;
};
Refusals* g_refusals = nullptr;

bool InstallDrawItems(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the effect emitters' guard");
        return false;
    }
    c.align(16);
    Xbyak::Label skips;
    c.L(skips);
    g_skips = reinterpret_cast<Skips*>(const_cast<u8*>(c.getCurr()));
    for (size_t i = 0; i < sizeof(Skips) / 4; i++) {
        c.dd(0);
    }
    const auto at = [&skips](size_t offset) { return rip + skips + static_cast<int>(offset); };

    const void* emitter = c.getCurr();
    Xbyak::Label missing;
    c.mov(rax, qword[rax + 0x10]);
    c.test(rax, rax);
    c.jz(missing);
    c.mov(cl, byte[rax + 0x71]);
    c.jmp(Hooks::Code(module_base, EmitterNext));
    // rax and rcx are free at the next draw node, which sets both before it reads them.
    c.L(missing);
    c.lock();
    c.inc(dword[at(offsetof(Skips, count))]);
    c.mov(rcx, qword[rsp + EffectSlot]);
    c.mov(qword[at(offsetof(Skips, effect))], rcx);
    for (u32 i = 0; i < 4; i++) {
        c.mov(rax, qword[rcx + static_cast<int>(i * 8)]);
        c.mov(qword[at(offsetof(Skips, words) + i * 8)], rax);
    }
    c.jmp(Hooks::Code(module_base, NextNode));

    if (!Hooks::Holds(module_base, Emitter) ||
        Hooks::Replace(module_base, Emitter, c, capacity, emitter) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the effects' draw items are not the expected code");
        g_skips = nullptr;
        return false;
    }
    return true;
}

bool InstallSpawns(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    if (capacity - c.getSize() < SpawnStubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the effect spawns' guard");
        return false;
    }
    c.align(16);
    Xbyak::Label refusals;
    c.L(refusals);
    g_refusals = reinterpret_cast<Refusals*>(const_cast<u8*>(c.getCurr()));
    for (size_t i = 0; i < sizeof(Refusals) / 4; i++) {
        c.dd(0);
    }
    const auto at = [&refusals](size_t offset) {
        return rip + refusals + static_cast<int>(offset);
    };

    const void* spawn = c.getCurr();
    Xbyak::Label refused;
    Xbyak::Label foreign;
    c.mov(dl, r10b);
    c.and_(dl, 0x18);
    c.jnz(refused);
    c.mov(rdi, qword[rbp - 0x40]);
    c.mov(r8d, dword[rax + 0x68]);
    // The record must hold a definition and name this emitter as its own.
    c.mov(r9, qword[r13 + 0x388]);
    c.imul(rdx, r8, RecordBytes);
    c.cmp(qword[r9 + rdx + 0x10], rax);
    c.jne(foreign);
    c.cmp(qword[r9 + rdx], 0);
    c.je(foreign);
    c.jmp(Hooks::Code(module_base, SpawnRecords));
    // rdx, rsi, r8 and r9 are free at the refusal, which calls the game's log.
    c.L(foreign);
    c.lock();
    c.inc(dword[at(offsetof(Refusals, count))]);
    c.mov(qword[at(offsetof(Refusals, emitter))], rax);
    c.mov(qword[at(offsetof(Refusals, record))], r8);
    c.mov(rsi, qword[r9 + rdx]);
    c.mov(qword[at(offsetof(Refusals, definition))], rsi);
    c.mov(rsi, qword[r9 + rdx + 0x10]);
    c.mov(qword[at(offsetof(Refusals, owner))], rsi);
    c.L(refused);
    c.jmp(Hooks::Code(module_base, SpawnRefused));

    if (!Hooks::Holds(module_base, SpawnFlags) || !Hooks::Holds(module_base, SpawnLoads) ||
        Hooks::Replace(module_base, SpawnFlags, c, capacity, spawn) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the effects' spawn queue is not the expected code");
        g_refusals = nullptr;
        return false;
    }
    return true;
}

void ReportRefusals() {
    if (g_refusals == nullptr) {
        return;
    }
    const u32 count = std::atomic_ref<u32>{g_refusals->count}.load(std::memory_order_relaxed);
    if (count == g_refusals->reported) {
        return;
    }
    g_refusals->reported = count;
    LOG_WARNING(Render_Vulkan,
                "GR2port: the game's effects refused {} spawns since the start, their record not "
                "their emitter's; the last emitter {:#x} named record {}, whose definition is "
                "{:#x} and emitter {:#x}",
                count, g_refusals->emitter, g_refusals->record, g_refusals->definition,
                g_refusals->owner);
}

bool InstallDistanceLimit(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    if (capacity - c.getSize() < DistanceStubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the effect emitters' distance limit");
        return false;
    }
    Xbyak::Label game_rate;
    const void* limit = c.getCurr();
    c.vmovss(xmm3, dword[rip + Hooks::Code(module_base, StepTime)]);
    c.vmulss(xmm3, xmm3, dword[rip + game_rate]);
    c.vminss(xmm0, xmm3, xmm0);
    c.vmulss(xmm0, xmm8, xmm0);
    c.jmp(Hooks::Code(module_base, DistanceLimitNext));
    c.L(game_rate);
    c.dd(std::bit_cast<u32>(GameRate));
    if (Hooks::Replace(module_base, DistanceLimit, c, capacity, limit) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the emitters' distance limit is not the expected code");
        return false;
    }
    return true;
}

} // namespace

bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    const bool draw_items = InstallDrawItems(module_base, c, capacity);
    const bool spawns = InstallSpawns(module_base, c, capacity);
    const bool distance_limit = InstallDistanceLimit(module_base, c, capacity);
    return draw_items && spawns && distance_limit;
}

void Report() {
    ReportRefusals();
    if (g_skips == nullptr) {
        return;
    }
    const u32 count = std::atomic_ref<u32>{g_skips->count}.load(std::memory_order_relaxed);
    if (count == g_skips->reported) {
        return;
    }
    g_skips->reported = count;
    LOG_WARNING(Render_Vulkan,
                "GR2port: the game's effects skipped {} draw items since the start, their "
                "effect's emitter at +0x10 gone; the last effect {:#x}, in state {}, held {:#x} "
                "{:#x} {:#x} {:#x}",
                count, g_skips->effect, g_skips->words[1] >> 32, g_skips->words[0],
                g_skips->words[1], g_skips->words[2], g_skips->words[3]);
}

} // namespace Gr2Port::EffectEmitter
