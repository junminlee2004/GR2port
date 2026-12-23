// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>

#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/game_memory.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/particle_tables.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/scene_ring.h"

namespace Gr2Port::ParticleTables {

namespace {

// The engine's manager: the buffer objects of the tables, one for each slot of its ring.
constexpr u64 ManagerEffects = 0x300;
constexpr u64 ManagerOwners = 0x320;
// A buffer object: its descriptor and its data.
constexpr u64 BufferDescriptor = 0x28;
constexpr u64 DescriptorData = 0x10;

// The simulation's tables, of effects and of owners, are zeros but for the effects that run: the
// engine's manager zeros both each frame, FUN_00766b70, then fills the record of each running
// effect and the owners of its emitters, FUN_00763370. A table's lines of 64 bytes, a bit each.
constexpr u64 TableLine = 64;
using TableLines = std::array<u64, Scene::MaxParticleOwners * sizeof(u64) / TableLine / 64>;
static_assert(Scene::MaxParticleEffectBytes <= Scene::MaxParticleOwners * sizeof(u64));
static_assert(Scene::ParticleEffectBytes % TableLine == 0);
constexpr u32 MaxEffects = Scene::MaxParticleEffectBytes / Scene::ParticleEffectBytes;
// An effect's record holds its first emitter's object, and the effect's emitters are that object
// and the ones below it, at most as many as a byte counts.
constexpr u64 EffectFirstObject = 0xb8;
constexpr u32 MaxEffectEmitters = 0xff;

void Mark(TableLines& lines, u64 first, u64 last) {
    for (u64 line = first; line <= last; line++) {
        lines[line / 64] |= u64{1} << (line % 64);
    }
}

// The lines a fill wrote, and the tables it wrote them in.
struct Fill {
    VAddr effects = 0;
    VAddr owners = 0;
    u32 calls = 0;
    // The effects did not name one pair of tables, or named places past the packet's room.
    bool broken = false;
    TableLines effect_lines{};
    TableLines owner_lines{};
};
// The fill in progress, on the thread that fills.
Fill g_filling;
// The last fill that ended, which the capture reads: the sequence is odd while it changes.
Fill g_filled;
std::atomic<u32> g_filled_sequence{0};

// A table of the simulation that is zeros but for the lines marked, as long as the engine has freed
// as many buffers as freed counts. Each slot of the manager's ring has its two tables.
struct ZeroedTable {
    VAddr table = 0;
    u64 bytes = 0;
    u32 freed = 0;
    TableLines lines{};
};
std::array<ZeroedTable, 8> g_zeroed_tables;
u32 g_next_zeroed = 0;
// The tables the manager zeroed for the fill in progress, on the thread that fills.
std::array<ZeroedTable, 2> g_zeroing;
u32 g_zeroing_count = 0;
// How many buffers the engine has freed.
std::atomic<u32> g_freed{0};

// What the packet of one of the ring's slots holds of a table: a bit for each line that may not
// be all zeros. A slot's packet keeps what the last frame in it wrote.
struct HeldTable {
    const u8* packet = nullptr;
    u32 generation = 0;
    u64 bytes = 0;
    TableLines lines;
};

// Whether held is for the packet the draw thread writes: its slot's memory, as the ring's
// generation tells, since a slot's new memory may come at an old one's address.
bool Holds(const HeldTable& held, const u8* packet, u64 bytes) {
    return held.packet == packet && held.generation == SceneRing::WritingGeneration() &&
           held.bytes == bytes;
}
std::array<HeldTable, SceneRing::Slots> g_held_owners;
std::array<HeldTable, SceneRing::Slots> g_held_effects;

// Makes the bytes at out, in the packet of the slot held is for, those at in, by reading all of
// them: writes the lines that are not zeros and zeros the ones the packet holds that are no
// longer. The packet is write-combined, and most of what it would take is zeros it holds already.
void CopyTable(HeldTable& held, const u8* packet, u8* out, VAddr source, u64 bytes) {
    const auto* const in = reinterpret_cast<const u8*>(source);
    if (!Holds(held, packet, bytes)) {
        // What the packet holds is not known: any line of the table may hold something.
        std::memcpy(out, in, bytes);
        held.packet = packet;
        held.generation = SceneRing::WritingGeneration();
        held.bytes = bytes;
        held.lines.fill(0);
        if (bytes != 0) {
            Mark(held.lines, 0, (bytes - 1) / TableLine);
        }
        return;
    }
    const u64 whole = bytes / TableLine;
    for (u64 line = 0; line < whole; line++) {
        std::array<u64, TableLine / sizeof(u64)> words;
        std::memcpy(words.data(), in + line * TableLine, TableLine);
        const bool set = (words[0] | words[1] | words[2] | words[3] | words[4] | words[5] |
                          words[6] | words[7]) != 0;
        u64& bits = held.lines[line / 64];
        const u64 bit = u64{1} << (line % 64);
        if (set) {
            std::memcpy(out + line * TableLine, words.data(), TableLine);
            bits |= bit;
        } else if ((bits & bit) != 0) {
            std::memset(out + line * TableLine, 0, TableLine);
            bits &= ~bit;
        }
    }
    std::memcpy(out + whole * TableLine, in + whole * TableLine, bytes - whole * TableLine);
}

// As CopyTable, for a table that is zeros but for the lines written, which are whole ones of the
// table: reads only those.
void CopyTable(HeldTable& held, const u8* packet, u8* out, VAddr source, u64 bytes,
               const TableLines& written) {
    const auto* const in = reinterpret_cast<const u8*>(source);
    if (!Holds(held, packet, bytes)) {
        std::memcpy(out, in, bytes);
        held.packet = packet;
        held.generation = SceneRing::WritingGeneration();
        held.bytes = bytes;
        held.lines = written;
        return;
    }
    for (u64 word = 0; word < written.size(); word++) {
        // The lines the packet holds that the fill left zeros, then the lines it wrote.
        for (u64 stale = held.lines[word] & ~written[word]; stale != 0; stale &= stale - 1) {
            std::memset(out + (word * 64 + std::countr_zero(stale)) * TableLine, 0, TableLine);
        }
        for (u64 fresh = written[word]; fresh != 0; fresh &= fresh - 1) {
            const u64 at = (word * 64 + std::countr_zero(fresh)) * TableLine;
            if (at < bytes) {
                std::memcpy(out + at, in + at, TableLine);
            }
        }
        held.lines[word] = written[word];
    }
}

// When the engine's manager has filled one effect of the simulation's tables, FUN_00763370:
// effect is the effect's number, record its record in the table of effects, owners the table of
// owners or null.
void OnEffectFilled(u32 effect, VAddr record, VAddr owners) {
    Fill& fill = g_filling;
    const VAddr effects = record - u64{effect} * Scene::ParticleEffectBytes;
    if (fill.calls++ == 0) {
        fill.effects = effects;
        fill.owners = owners;
    } else if (fill.effects != effects || fill.owners != owners) {
        fill.broken = true;
    }
    if (effect >= MaxEffects) {
        fill.broken = true;
        return;
    }
    constexpr u64 RecordLines = Scene::ParticleEffectBytes / TableLine;
    Mark(fill.effect_lines, effect * RecordLines, effect * RecordLines + RecordLines - 1);
    if (owners == 0) {
        return;
    }
    // The function wrote the effect's number into the owner of each of its emitters, from the
    // first one down: the owners that hold it there are the ones it wrote, or zeros.
    const u32 first = Load<u32>(record + EffectFirstObject);
    if (first >= Scene::MaxParticleOwners) {
        fill.broken = true;
        return;
    }
    u32 emitters = 0;
    while (emitters < MaxEffectEmitters && emitters <= first &&
           Load<u32>(owners + u64{first - emitters} * OwnerBytes) == effect) {
        emitters++;
    }
    if (emitters != 0) {
        Mark(fill.owner_lines, u64{first - emitters + 1} * OwnerBytes / TableLine,
             u64{first} * OwnerBytes / TableLine);
    }
}

// When manager, the engine's, has filled the simulation's tables, FUN_00766b70.
void OnTablesFilled(VAddr manager) {
    // The fill wrote the slot the ring names, as FUN_00766b70 reads it.
    const VAddr ring = Load<VAddr>(manager + ManagerRing);
    const s32 slot = ring != 0 ? Load<s32>(ring) : -1;
    Fill& fill = g_filling;
    if (slot < 0 || slot >= Load<s32>(ring + 4)) {
        fill.broken = true;
    } else {
        const auto [effects, owners] = TablesOf(manager, static_cast<u32>(slot));
        fill.broken = fill.broken || effects == 0 || owners == 0 ||
                      (fill.calls != 0 && (fill.effects != effects || fill.owners != owners));
        fill.effects = effects;
        fill.owners = owners;
    }
    // A table the manager zeroed for this fill is zeros but for the lines the fill wrote.
    for (u32 i = 0; i < g_zeroing_count && !fill.broken; i++) {
        ZeroedTable& zeroed = g_zeroing[i];
        if (zeroed.table == fill.effects || zeroed.table == fill.owners) {
            zeroed.lines = zeroed.table == fill.effects ? fill.effect_lines : fill.owner_lines;
            g_zeroed_tables[g_next_zeroed] = zeroed;
            g_next_zeroed = (g_next_zeroed + 1) % g_zeroed_tables.size();
        }
    }
    g_zeroing_count = 0;
    g_filled_sequence.fetch_add(1, std::memory_order_acq_rel);
    std::memcpy(static_cast<void*>(&g_filled), &fill, sizeof(fill));
    g_filled_sequence.fetch_add(1, std::memory_order_release);
    fill = {};
}

// In place of the memset with which FUN_00766b70 zeros a table of the simulation before it fills
// it: when the table holds zeros but for the lines its last fill wrote, zeros those lines alone.
void* PS4_SYSV_ABI ClearTable(void* table, s32 value, u64 bytes) {
    const VAddr address = reinterpret_cast<VAddr>(table);
    const u32 freed = g_freed.load(std::memory_order_acquire);
    const auto zeroed = std::ranges::find(g_zeroed_tables, address, &ZeroedTable::table);
    if (address != 0 && zeroed != g_zeroed_tables.end() && value == 0 && zeroed->bytes == bytes &&
        zeroed->freed == freed) {
        auto* const out = static_cast<u8*>(table);
        for (u64 word = 0; word < zeroed->lines.size(); word++) {
            for (u64 written = zeroed->lines[word]; written != 0; written &= written - 1) {
                const u64 at = (word * 64 + std::countr_zero(written)) * TableLine;
                if (at < bytes) {
                    std::memset(out + at, 0, std::min(TableLine, bytes - at));
                }
            }
        }
    } else {
        std::memset(table, value, bytes);
    }
    // The coming fill writes the table anew.
    if (zeroed != g_zeroed_tables.end()) {
        zeroed->table = 0;
    }
    if (value == 0 && g_zeroing_count < g_zeroing.size()) {
        ZeroedTable& zeroing = g_zeroing[g_zeroing_count++];
        zeroing.table = address;
        zeroing.bytes = bytes;
        zeroing.freed = freed;
    }
    return table;
}

// When the engine frees the memory of a buffer, FUN_00771390: a table found at an address since
// may be another one.
void OnBufferFreed() {
    g_freed.fetch_add(1, std::memory_order_acq_rel);
}

// The engine's manager fills the simulation's tables in FUN_00766b70, an effect at a time in
// FUN_00763370(manager, effect, record, object, owners): mov rax, [rcx]; test rax, rax.
constexpr Hooks::Entry TablesFill{0x766b70, 6, Hooks::FramePrologue};
constexpr Hooks::Entry EffectFill{0x763370, 6, {0x48, 0x8b, 0x01, 0x48, 0x85, 0xc0}};

void PS4_SYSV_ABI OnParticleEffect(u32, const Hooks::Arguments* arguments, u64) {
    OnEffectFilled(static_cast<u16>(arguments->rsi), arguments->rdx, arguments->r8);
}

void PS4_SYSV_ABI OnParticleTables(u32, const Hooks::Arguments* arguments, u64) {
    OnTablesFilled(arguments->rdi);
}

// FUN_00766b70's two calls of memset, which zero the owners and the effects of the ring's slot
// before the fill. FUN_00771390 frees a buffer's memory, the tables' among others.
constexpr Hooks::Entry ClearOwners{0x766bd7, 5, {0xe8, 0xd4, 0x17, 0x09, 0x01}};
constexpr VAddr ClearOwnersNext = ClearOwners.address + ClearOwners.size;
constexpr Hooks::Entry ClearEffects{0x766c20, 5, {0xe8, 0x8b, 0x17, 0x09, 0x01}};
constexpr VAddr ClearEffectsNext = ClearEffects.address + ClearEffects.size;
constexpr Hooks::Entry FreeBuffer{0x771390, 6, Hooks::FramePrologueR14};

void PS4_SYSV_ABI OnFreeBuffer(u32, const Hooks::Registers*, u64) {
    OnBufferFreed();
}

} // namespace

VAddr BufferData(VAddr buffer_object) {
    const VAddr descriptor = Load<VAddr>(buffer_object + BufferDescriptor);
    return descriptor != 0 ? Load<VAddr>(descriptor + DescriptorData) : 0;
}

Tables TablesOf(VAddr manager, u32 slot) {
    return {
        .effects = BufferData(Load<VAddr>(manager + ManagerEffects + slot * 8)),
        .owners = BufferData(Load<VAddr>(manager + ManagerOwners + slot * 8)),
    };
}

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    const Hooks::Result effect_filled =
        Hooks::ObserveReturn(module_base, EffectFill, c, capacity, &OnParticleEffect, 0);
    const Hooks::Result tables_filled =
        Hooks::ObserveReturn(module_base, TablesFill, c, capacity, &OnParticleTables, 0);
    if (effect_filled == Hooks::Result::Mismatch || tables_filled == Hooks::Result::Mismatch) {
        LOG_ERROR(Render_Vulkan, "GR2port: the particle tables' fill is not the expected code");
    } else if (Hooks::Hooked(effect_filled) && Hooks::Hooked(tables_filled) &&
               Hooks::Hooked(
                   Hooks::ObserveEntry(module_base, FreeBuffer, c, capacity, &OnFreeBuffer, 0))) {
        // The manager zeros the lines a table's last fill wrote, not the whole table.
        using namespace Xbyak::util;
        const auto clear = [&](VAddr next) {
            const void* stub = c.getCurr();
            c.mov(rax, reinterpret_cast<u64>(&ClearTable));
            c.call(rax);
            c.jmp(Hooks::Code(module_base, next));
            return stub;
        };
        if (Hooks::Replace(module_base, ClearOwners, c, capacity, clear(ClearOwnersNext)) !=
                Hooks::Result::Hooked ||
            Hooks::Replace(module_base, ClearEffects, c, capacity, clear(ClearEffectsNext)) !=
                Hooks::Result::Hooked) {
            LOG_ERROR(Render_Vulkan,
                      "GR2port: the particle tables' zeroing is not the expected code");
        }
    }
}

void Write(u8* packet, const Tables& tables, u64 effect_bytes, u64 owner_bytes) {
    // The lines the last fill wrote, when it filled these tables and no fill ended meanwhile.
    static Fill filled;
    const u32 sequence = g_filled_sequence.load(std::memory_order_acquire);
    std::memcpy(static_cast<void*>(&filled), &g_filled, sizeof(filled));
    const bool known =
        (sequence & 1) == 0 && g_filled_sequence.load(std::memory_order_acquire) == sequence &&
        !filled.broken && filled.effects == tables.effects && filled.owners == tables.owners &&
        effect_bytes % TableLine == 0 && owner_bytes % TableLine == 0;
    const u32 writing = SceneRing::WritingSlot();
    u8* const effects_out = packet + Scene::ParticleEffectsOffset;
    u8* const owners_out = packet + Scene::ParticleOwnersOffset;
    if (known) {
        CopyTable(g_held_effects[writing], packet, effects_out, tables.effects, effect_bytes,
                  filled.effect_lines);
        CopyTable(g_held_owners[writing], packet, owners_out, tables.owners, owner_bytes,
                  filled.owner_lines);
    } else {
        CopyTable(g_held_effects[writing], packet, effects_out, tables.effects, effect_bytes);
        CopyTable(g_held_owners[writing], packet, owners_out, tables.owners, owner_bytes);
    }
}

} // namespace Gr2Port::ParticleTables
