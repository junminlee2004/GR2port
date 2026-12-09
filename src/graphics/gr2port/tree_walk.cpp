// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/logging/log.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/tree_walk.h"

namespace Gr2Port::TreeWalk {

namespace {

// FUN_0160e070(object, flag): the object's update (vtable +0x90), its world transform
// (FUN_0160c0e0), each child of type 5 without flag 0x20 at +0x328 by calling itself, then its
// bounds (FUN_0160e120). Children hang off a list: head at +0x1c0, end at +0x1c8, count at
// +0x1e0; a link's child is at +0x20 and the child's next link at +0x198.
constexpr Hooks::Entry Walk{0x160e070, 6, Hooks::FramePrologue};
constexpr VAddr Transform = 0x160c0e0;
constexpr VAddr Bounds = 0x160e120;

using UpdateFunction = u64 PS4_SYSV_ABI (*)(u64 object, u32 flag);
using TransformFunction = u64 PS4_SYSV_ABI (*)(u64 object);
using BoundsFunction = u64 PS4_SYSV_ABI (*)(u64 object, u32 flag);

TransformFunction g_transform = nullptr;
BoundsFunction g_bounds = nullptr;

template <typename T>
T Read(u64 address) {
    return *reinterpret_cast<const T*>(address);
}

// The lines of an object the walk, the transform and the bounds read.
void Prefetch(u64 object) {
    for (const u64 line : {0x0, 0x80, 0x180, 0x1c0, 0x280, 0x2c0, 0x300}) {
        __builtin_prefetch(reinterpret_cast<const void*>(object + line));
    }
}

// The child a link holds, or 0 at the list's end.
u64 ChildOf(u64 link, u64 end) {
    return link == end || link == 0 ? 0 : Read<u64>(link + 0x20);
}

u64 PS4_SYSV_ABI Walked(u64 object, u32 flag) {
    const auto update = Read<UpdateFunction>(Read<u64>(object) + 0x90);
    Core::Recompiled::Call(update, object, flag);
    Core::Recompiled::Call(g_transform, object);
    if (Read<s32>(object + 0x1e0) != 0) {
        const u64 end = object + 0x1c8;
        u64 link = Read<u64>(object + 0x1c0);
        while (const u64 child = ChildOf(link, end)) {
            if (Read<u16>(child + 0x80) == 5 && (Read<u8>(child + 0x328) & 0x20) == 0) {
                // The game reads the next link after the subtree; this load only warms it.
                if (const u64 next = ChildOf(Read<u64>(child + 0x198), end)) {
                    Prefetch(next);
                }
                Walked(child, 0);
            }
            link = Read<u64>(child + 0x198);
        }
    }
    return Core::Recompiled::Call(g_bounds, object, flag & 0xff);
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    if (!Hooks::Hooked(Hooks::Replace(module_base, Walk, c, capacity,
                                      reinterpret_cast<const void*>(&Walked)))) {
        LOG_ERROR(Render_Vulkan, "GR2port: the object tree walk is not the expected code");
        return;
    }
    const auto at = [&](VAddr address) { return module_base + address - Hooks::CodeBase; };
    g_transform = reinterpret_cast<TransformFunction>(at(Transform));
    g_bounds = reinterpret_cast<BoundsFunction>(at(Bounds));
}

} // namespace Gr2Port::TreeWalk
