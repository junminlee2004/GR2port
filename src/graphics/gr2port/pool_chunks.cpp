// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstddef>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "core/tls.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/pool_chunks.h"

namespace Gr2Port::PoolChunks {

namespace {

// What a thread holds of the pools of the view whose render entries it builds: each chunk's next
// free byte and its end, as offsets in the pool.
struct Chunks {
    u64 view;
    u32 item_next;
    u32 item_end;
    u32 constants_next;
    u32 constants_end;
};
thread_local Chunks t_chunks{};

// The first spare word of a thread's block of the game's thread data holds the address of the
// thread's chunks once it has built render entries. The game and its libraries leave the word
// alone.
constexpr size_t ChunksWord = offsetof(Core::Tcb, tcb_spare);

// The game's code keeps data in the 128 bytes below its stack pointer.
constexpr u32 RedZone = 0x80;

// A pool of a view: the offsets of its size in bytes, its memory and its cursor, the offset of
// its free room. The entry makers take room with lock xadd [view + cursor], size.
struct Pool {
    u32 bytes;
    u32 memory;
    u32 cursor;
    // The room a thread takes at once.
    u32 chunk;
    // The thread's next free byte in Chunks; the chunk's end follows it.
    u32 next;
};
constexpr Pool ItemPool{0xb5c, 0xb60, 0xb68, 0x1000, offsetof(Chunks, item_next)};
constexpr Pool ConstantsPool{0xb88, 0xb90, 0xb98, 0x3000, offsetof(Chunks, constants_next)};

// A lock xadd of the entry makers (FUN_013f94c0 to FUN_0141dca0): its address, its REX prefix (0:
// none) and its ModRM byte. The code after each writes the flags before it reads them.
struct Site {
    u32 address;
    u8 rex;
    u8 modrm;
};
constexpr Site ItemSites[]{
    {0x13f95d7, 0x41, 0x9b}, {0x13f9b9e, 0x00, 0x81}, {0x13fc15c, 0x41, 0x8a},
    {0x13fd016, 0x41, 0x81}, {0x13fe233, 0x41, 0x82}, {0x13fef5b, 0x41, 0x81},
    {0x13fffcc, 0x41, 0x9a}, {0x14017e7, 0x00, 0x8f}, {0x14019f4, 0x00, 0x8f},
    {0x1401b25, 0x41, 0x8a}, {0x14062ff, 0x00, 0x90}, {0x14070b7, 0x41, 0x89},
    {0x1407e5b, 0x41, 0x9b}, {0x1408c79, 0x00, 0x81}, {0x1408f15, 0x00, 0x86},
    {0x1409b92, 0x00, 0x8b}, {0x140c446, 0x41, 0x81}, {0x140d579, 0x41, 0x83},
    {0x140ee96, 0x00, 0x81}, {0x140f421, 0x00, 0x90}, {0x1410457, 0x00, 0x86},
    {0x14117df, 0x00, 0x87}, {0x141198c, 0x00, 0x82}, {0x1411f97, 0x00, 0x86},
    {0x14141bf, 0x00, 0x91}, {0x1416541, 0x00, 0x8a}, {0x14166fa, 0x00, 0x82},
    {0x1417f9b, 0x00, 0x88}, {0x1418f07, 0x00, 0x90}, {0x141a6dc, 0x41, 0xb2},
    {0x141acc5, 0x41, 0x86}, {0x141bf49, 0x00, 0x81}, {0x141c1d4, 0x00, 0x82},
    {0x141c350, 0x00, 0x91},
};
constexpr Site ConstantsSites[]{
    {0x13f95e7, 0x41, 0x8b}, {0x13f9bad, 0x44, 0xb9}, {0x13fc16c, 0x41, 0x9a},
    {0x13fd026, 0x45, 0x99}, {0x13fe243, 0x41, 0x9a}, {0x13fef6b, 0x45, 0x99},
    {0x13fffdc, 0x41, 0x82}, {0x14017f6, 0x00, 0x9f}, {0x1401a03, 0x00, 0x9f},
    {0x1401b35, 0x41, 0x9a}, {0x1406316, 0x00, 0x90}, {0x14070cf, 0x41, 0x89},
    {0x1407e6b, 0x41, 0x8b}, {0x1408c88, 0x00, 0x99}, {0x1408f2c, 0x00, 0x86},
    {0x1409ba1, 0x00, 0xb3}, {0x140c456, 0x45, 0x99}, {0x140d589, 0x41, 0x8b},
    {0x140eea5, 0x00, 0x99}, {0x140f430, 0x00, 0xb0}, {0x141046e, 0x00, 0x86},
    {0x14117f6, 0x00, 0x87}, {0x14119a3, 0x00, 0x82}, {0x1411fb1, 0x00, 0x86},
    {0x14141d9, 0x00, 0xb9}, {0x1416709, 0x00, 0x9a}, {0x1417faa, 0x00, 0xb0},
    {0x1418f16, 0x00, 0x98}, {0x141a6ec, 0x45, 0x82}, {0x141acd5, 0x41, 0x9e},
    {0x141bf58, 0x44, 0x99}, {0x141c1e3, 0x00, 0xaa}, {0x141c35f, 0x00, 0xa9},
    {0x14208f9, 0x41, 0x8d}, {0x1420a0e, 0x44, 0x88}, {0x1420b01, 0x44, 0x88},
    {0x1420bd4, 0x44, 0x88}, {0x1420cbd, 0x00, 0x88}, {0x1420d94, 0x44, 0x88},
};

// The most bytes of the stub area one site takes: its stub and the jump to it.
constexpr size_t StubBytes = 256;

// The site's instruction, lock xadd [base + cursor], size.
Hooks::Entry Instruction(const Site& site, const Pool& pool) {
    Hooks::Entry entry{site.address, 0, {}};
    const auto add = [&entry](u32 byte) { entry.bytes[entry.size++] = static_cast<u8>(byte); };
    add(0xf0);
    if (site.rex != 0) {
        add(site.rex);
    }
    add(0x0f);
    add(0xc1);
    add(site.modrm);
    for (u32 shift = 0; shift < 32; shift += 8) {
        add(pool.cursor >> shift);
    }
    return entry;
}

// Puts a stub in the site's place, which gives the size register the offset of its room as the
// instruction does.
bool Hook(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity, const Site& site,
          const Pool& pool) {
    using namespace Xbyak::util;
    constexpr auto Near = Xbyak::CodeGenerator::T_NEAR;
    const Hooks::Entry entry = Instruction(site, pool);
    if (!Hooks::Holds(module_base, entry) ||
        capacity - c.getSize() < StubBytes + Hooks::MaxStubBytes) {
        return false;
    }
    const int base_index = (site.modrm & 7) | (site.rex & 1) << 3;
    const int size_index = (site.modrm >> 3 & 7) | (site.rex & 4) << 1;
    // Two registers the instruction leaves alone: the thread's chunks and the chunk's new offset.
    int spare[2];
    size_t spares = 0;
    for (const int index : {Xbyak::Operand::RAX, Xbyak::Operand::RCX, Xbyak::Operand::RDX,
                            Xbyak::Operand::RSI, Xbyak::Operand::RDI}) {
        if (index != base_index && index != size_index && spares < 2) {
            spare[spares++] = index;
        }
    }
    const Xbyak::Reg64 base{base_index};
    const Xbyak::Reg32 size{size_index};
    const Xbyak::Reg64 block{spare[0]};
    const Xbyak::Reg64 next64{spare[1]};
    const Xbyak::Reg32 next{spare[1]};
    const auto chunks = [&](size_t field) { return block + static_cast<u32>(field); };
    const u8* const stub = c.getCurr();
    const u8* const back = Hooks::Code(module_base, entry.address) + entry.size;
    Xbyak::Label take, refill, game, zeroed;
    c.lea(rsp, ptr[rsp - RedZone]);
    c.push(block);
    c.push(next64);
    Hooks::ThreadBlock(c, block);
    c.mov(block, ptr[block + ChunksWord]);
    c.test(block, block);
    c.jz(game, Near);
    c.cmp(qword[chunks(offsetof(Chunks, view))], base);
    c.jne(game, Near);
    c.L(take);
    c.mov(next, dword[chunks(pool.next)]);
    c.add(next, size);
    c.cmp(next, dword[chunks(pool.next + sizeof(u32))]);
    c.ja(refill, Near);
    c.mov(dword[chunks(pool.next)], next);
    c.sub(next, size);
    c.mov(size, next);
    c.pop(next64);
    c.pop(block);
    c.lea(rsp, ptr[rsp + RedZone]);
    c.jmp(back, Near);
    // The chunk is used up: the next one comes from the pool, unless the room is larger than it.
    c.L(refill);
    c.cmp(size, pool.chunk);
    c.ja(game, Near);
    c.mov(next, pool.chunk);
    c.lock();
    c.xadd(dword[base + pool.cursor], next);
    // The chunk is zeroed where it ends before the pool's last sixteenth, which holds the item
    // pool's sort keys. rep stosb loads its cache lines as one stream.
    c.push(rax);
    c.push(rcx);
    c.push(rdi);
    c.push(base);
    c.push(next64);
    c.mov(rax, ptr[rsp + 8]);
    c.mov(edi, dword[rsp]);
    c.mov(ecx, dword[rax + pool.bytes]);
    c.shr(ecx, 4);
    c.lea(ecx, ptr[rcx + rdi + pool.chunk]);
    c.cmp(ecx, dword[rax + pool.bytes]);
    c.ja(zeroed);
    c.add(rdi, ptr[rax + pool.memory]);
    c.xor_(eax, eax);
    c.mov(ecx, pool.chunk);
    c.rep();
    c.stosb();
    c.L(zeroed);
    c.add(rsp, 16);
    c.pop(rdi);
    c.pop(rcx);
    c.pop(rax);
    c.mov(dword[chunks(pool.next)], next);
    c.add(next, pool.chunk);
    c.mov(dword[chunks(pool.next + sizeof(u32))], next);
    c.jmp(take, Near);
    // The thread builds no entries of this view, or the room is larger than a chunk.
    c.L(game);
    c.pop(next64);
    c.pop(block);
    c.lea(rsp, ptr[rsp + RedZone]);
    c.lock();
    c.xadd(dword[base + pool.cursor], size);
    c.jmp(back, Near);
    return Hooks::Replace(module_base, entry, c, capacity, stub) == Hooks::Result::Hooked;
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    u32 left = 0;
    for (const Site& site : ItemSites) {
        left += !Hook(module_base, c, capacity, site, ItemPool);
    }
    for (const Site& site : ConstantsSites) {
        left += !Hook(module_base, c, capacity, site, ConstantsPool);
    }
    if (left != 0) {
        LOG_ERROR(Render_Vulkan, "GR2port: {} pool cursors of the render entries are not hooked",
                  left);
    }
}

void Begin(u64 view) {
    t_chunks = {.view = view};
    // A thread without a block finds no chunks and takes room as the game does.
    if (Core::Tcb* const block = Core::GetTcbBase()) {
        block->tcb_spare[0] = &t_chunks;
    }
}

void End() {
    t_chunks.view = 0;
}

} // namespace Gr2Port::PoolChunks
