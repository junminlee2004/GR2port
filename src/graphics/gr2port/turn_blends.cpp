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
#include "graphics/gr2port/turn_blends.h"

namespace Gr2Port::TurnBlends {

namespace {

// The game's code goes a fixed part t of the way from one rotation to another. It multiplies the
// angle between them by {1, 1 - t, t, 1 - t}, or, where the two are almost the same, adds up 1 - t
// of the one and t of the other.
struct Blend {
    float part;
    // vmulps scaled, angle, [{1, 1 - t, t, 1 - t}], then vmulps angle, angle, [the same * 2 / pi].
    Hooks::Entry angles;
    int scaled;
    int angle;
    // vmovaps, [1 - t] and vmovaps, [t], into the same register.
    Hooks::Entry kept;
    Hooks::Entry taken;
    int plain;
};
constexpr u32 AnglesBytes = 16;

constexpr std::array Blends{
    // FUN_008fcb60: a rotation for Kat's scarf trails that of her body.
    Blend{0.1f,
          {0x8fe722, 8, {0xc5, 0x78, 0x59, 0x2d, 0x46, 0x78, 0xf4, 0x00}},
          13,
          0,
          {0x8fe823, 8, {0xc5, 0xf8, 0x28, 0x35, 0x65, 0x77, 0xf4, 0x00}},
          {0x8fe85a, 8, {0xc5, 0xf8, 0x28, 0x35, 0x3e, 0x77, 0xf4, 0x00}},
          6},
    // FUN_00901720: the speed streaks and the flecks follow the way she flies.
    Blend{0.15f,
          {0x904977, 8, {0xc5, 0xf0, 0x59, 0x2d, 0x81, 0x19, 0xf4, 0x00}},
          5,
          1,
          {0x904a74, 8, {0xc5, 0xf8, 0x28, 0x1d, 0xa4, 0x18, 0xf4, 0x00}},
          {0x904a9a, 8, {0xc5, 0xf8, 0x28, 0x1d, 0x9e, 0x15, 0xf4, 0x00}},
          3},
    Blend{0.04f,
          {0x905110, 8, {0xc5, 0xf0, 0x59, 0x2d, 0x58, 0x12, 0xf4, 0x00}},
          5,
          1,
          {0x90520d, 8, {0xc5, 0xf8, 0x28, 0x1d, 0x7b, 0x11, 0xf4, 0x00}},
          {0x905233, 8, {0xc5, 0xf8, 0x28, 0x1d, 0x65, 0x11, 0xf4, 0x00}},
          3},
    // FUN_0156dce0: the camera of a Special Attack in flight levels itself.
    Blend{0.035f,
          {0x156f1ec, 8, {0xc5, 0xd0, 0x59, 0x25, 0x1c, 0x5c, 0x33, 0x00}},
          4,
          5,
          {0x156f2f6, 8, {0xc5, 0xf8, 0x28, 0x25, 0x32, 0x5b, 0x33, 0x00}},
          {0x156f31c, 8, {0xc5, 0xf8, 0x28, 0x25, 0x1c, 0x5b, 0x33, 0x00}},
          4},
};

// The stubs.
constexpr size_t StubBytes = 6144;

VAddr g_module_base = 0;

using Vector = std::array<float, 4>;

// What is left of the way after this frame, with the part that a 30 fps frame goes.
float Kept(float part) {
    float frames;
    std::memcpy(&frames, Hooks::Code(g_module_base, FrameShare), sizeof(frames));
    return std::pow(1.0f - part, frames);
}

void PS4_SYSV_ABI Angles(float part, Vector* scaled, Vector* angle) {
    const float kept = Kept(part);
    const Vector parts{1.0f, kept, 1.0f - kept, kept};
    for (size_t i = 0; i < parts.size(); ++i) {
        (*scaled)[i] = (*angle)[i] * parts[i];
        (*angle)[i] = (*scaled)[i] * 0.63661975f;
    }
}

void PS4_SYSV_ABI PlainKept(float part, Vector* plain) {
    plain->fill(Kept(part));
}

void PS4_SYSV_ABI PlainTaken(float part, Vector* plain) {
    plain->fill(1.0f - Kept(part));
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    g_module_base = module_base;
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the hooks of the rotations around Kat");
        return;
    }
    bool hooked = true;
    // Calls function(part, first, second) with the saved vector registers of those numbers.
    const auto replace = [&](const Hooks::Entry& entry, u32 size, auto function, float part,
                             int first, int second) {
        const void* stub = c.getCurr();
        Hooks::SaveRegisters(c);
        c.mov(eax, std::bit_cast<u32>(part));
        c.vmovd(xmm0, eax);
        c.lea(rdi, ptr[rsp + first * Hooks::SavedVectorBytes]);
        c.lea(rsi, ptr[rsp + second * Hooks::SavedVectorBytes]);
        c.mov(rax, reinterpret_cast<u64>(function));
        c.call(rax);
        Hooks::RestoreRegisters(c);
        c.jmp(Hooks::Code(module_base, entry.address + size));
        hooked &= Hooks::Replace(module_base, entry, c, capacity, stub) == Hooks::Result::Hooked;
    };
    for (const Blend& blend : Blends) {
        replace(blend.angles, AnglesBytes, &Angles, blend.part, blend.scaled, blend.angle);
        replace(blend.kept, blend.kept.size, &PlainKept, blend.part, blend.plain, blend.plain);
        replace(blend.taken, blend.taken.size, &PlainTaken, blend.part, blend.plain, blend.plain);
    }
    if (!hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the rotations around Kat are not the expected code");
    }
}

} // namespace Gr2Port::TurnBlends
