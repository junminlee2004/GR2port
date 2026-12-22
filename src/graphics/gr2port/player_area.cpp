// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "common/logging/log.h"
#include "core/game_check/game_patches.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/player_area.h"

namespace Gr2Port::PlayerArea {

namespace {

// FUN_0099ffe0 finds the player's area with two walks down the tree of areas.
// FUN_009a0cd0(area, smallest, found) returns whether the player is in the area, and keeps the
// smallest of the areas that hold the player in none of their child areas. If there is none,
// FUN_009a0e10(area, place, nearest, found) keeps the one nearest to a place of the areas without
// child areas.
constexpr Hooks::Entry FindSmallest{0x9a0cd0, 6, Hooks::FramePrologue};
constexpr Hooks::Entry FindNearest{0x9a0e10, 6, Hooks::FramePrologue};

// The box around the player that the game tests against the areas' boxes each frame.
constexpr VAddr PlayerBox = 0x1efadd8;
// The kind of the areas, and the list of kinds, whose records name the kind each one comes from.
constexpr VAddr AreaKind = 0x1ec35b4;
constexpr VAddr Kinds = 0x1f30160;
constexpr u64 BaseKind = 0x14;

// Fields of an object: its kind, the link to its next sibling and the list of its children, whose
// links hold a child each.
constexpr u64 Kind = 0x28;
constexpr u64 NextLink = 0x198;
constexpr u64 FirstLink = 0x1c0;
constexpr u64 LastLink = 0x1c8;
constexpr u64 LinkedObject = 0x20;
// A quaternion and a position, 16 bytes each: the object's transform in its parent and in the
// world.
constexpr u64 LocalTransform = 0x290;
constexpr u64 WorldTransform = 0x2b0;

// Fields of an area: its boxes in its own axes and in the world, grown by its margin; its model, 0
// until it loads; whether the box in the world meets the player's; whether the area only stands in
// for its one child area; and its margin in metres. The box of a model lies at an offset kept at
// ModelBox, from there.
constexpr u64 OwnBox = 0x2d0;
constexpr u64 Model = 0x488;
constexpr u64 WorldBox = 0x540;
constexpr u64 MeetsPlayer = 0x59c;
constexpr u64 StandIn = 0x5df;
constexpr u64 Margin = 0x614;
constexpr u64 ModelBox = 0x1c;
// More than rounding moves the sides of a box when a margin comes off it, in metres.
constexpr float Rounding = 0.001f;

VAddr g_module_base = 0;
// How many times the file's margins the areas' margins are.
float g_margin_scale = 1.0f;

struct Box {
    std::array<float, 4> low;
    std::array<float, 4> high;
};

template <typename T>
T Read(u64 address) {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(value));
    return value;
}

template <typename T>
T Global(VAddr address) {
    return Read<T>(g_module_base + address - Hooks::CodeBase);
}

bool IsArea(u64 object) {
    const u32 area = Global<u32>(AreaKind);
    const u64 kinds = Read<u64>(Read<u64>(Global<u64>(Kinds)) + 8);
    u32 kind = Read<u32>(object + Kind);
    while (kind != 0 && kind != area) {
        kind = Read<u32>(Read<u64>(kinds + (kind - 1) * sizeof(u64)) + BaseKind);
    }
    return kind != 0;
}

// Calls visit with each child area of an area.
template <typename Visit>
void ForEachChild(u64 area, const Visit& visit) {
    u64 link = Read<u64>(area + FirstLink);
    while (link != 0 && link != area + LastLink) {
        const u64 child = Read<u64>(link + LinkedObject);
        if (child == 0) {
            return;
        }
        if (IsArea(child)) {
            visit(child);
        }
        link = Read<u64>(child + NextLink);
    }
}

// The margin the game's file gives an area.
float FileMargin(u64 area) {
    return Read<float>(area + Margin) / g_margin_scale;
}

Box Grown(Box box, float margin) {
    for (size_t i = 0; i < 3; i++) {
        box.low[i] -= margin;
        box.high[i] += margin;
    }
    return box;
}

bool Holds(const Box& outer, const Box& inner) {
    for (size_t i = 0; i < 3; i++) {
        if (inner.low[i] < outer.low[i] || inner.high[i] > outer.high[i]) {
            return false;
        }
    }
    return true;
}

// One of the boxes the game keeps for an area, with the file's margin in place of the area's. If it
// has child areas, the box still holds theirs with the margins the setting gives them.
Box WithFileMargin(u64 area, u64 box) {
    return Grown(Read<Box>(area + box), FileMargin(area) - Read<float>(area + Margin));
}

// The box along the axes that holds box, transformed by the transform at an address.
Box Transformed(const Box& box, u64 transform) {
    const auto [x, y, z, w] = Read<std::array<float, 4>>(transform);
    const auto position = Read<std::array<float, 3>>(transform + 16);
    const std::array<std::array<float, 3>, 3> rows{{
        {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)},
        {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)},
        {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)},
    }};
    Box result{};
    for (size_t i = 0; i < 3; i++) {
        float middle = position[i];
        float half = 0.0f;
        for (size_t j = 0; j < 3; j++) {
            middle += rows[i][j] * (box.high[j] + box.low[j]) * 0.5f;
            half += std::abs(rows[i][j]) * (box.high[j] - box.low[j]) * 0.5f;
        }
        result.low[i] = middle - half;
        result.high[i] = middle + half;
    }
    return result;
}

// The box in an area's own axes that holds its model and the boxes of its child areas, each grown
// by the file's margin. The game builds it the same way with its margins (FUN_00985820).
Box Content(u64 area) {
    const u64 model_box = Read<u64>(area + Model) + ModelBox;
    Box content = Read<Box>(model_box + Read<s32>(model_box));
    // Without the area's margin, the box the game keeps goes past the model only where the box of
    // a child area does, so most areas need no look at their children.
    if (Holds(Grown(content, Rounding),
              Grown(Read<Box>(area + OwnBox), -Read<float>(area + Margin)))) {
        return content;
    }
    ForEachChild(area, [&](u64 child) {
        if (Read<u64>(child + Model) == 0) {
            return;
        }
        const Box box =
            Grown(Transformed(Content(child), child + LocalTransform), FileMargin(child));
        for (size_t i = 0; i < 3; i++) {
            content.low[i] = std::min(content.low[i], box.low[i]);
            content.high[i] = std::max(content.high[i], box.high[i]);
        }
    });
    return content;
}

bool Meet(const Box& a, const Box& b) {
    for (size_t i = 0; i < 3; i++) {
        if (a.low[i] > b.high[i] || b.low[i] > a.high[i]) {
            return false;
        }
    }
    return true;
}

bool PS4_SYSV_ABI OnFindSmallest(u64 area, float* smallest, u64* found) {
    // The box with the file's margins lies inside this one, and holds those of the child areas.
    const Box player = Read<Box>(Global<u64>(PlayerBox));
    if (Read<u8>(area + MeetsPlayer) == 0 || !Meet(WithFileMargin(area, WorldBox), player)) {
        return false;
    }
    bool has_child = false;
    bool in_child = false;
    ForEachChild(area, [&](u64 child) {
        has_child = true;
        in_child |= OnFindSmallest(child, smallest, found);
    });
    if (Read<u8>(area + StandIn) != 0) {
        return false;
    }
    if (in_child) {
        return true;
    }
    Box own = WithFileMargin(area, OwnBox);
    if (has_child) {
        const float margin = FileMargin(area);
        const Box content = Content(area);
        if (!Meet(Grown(Transformed(content, area + WorldTransform), margin), player)) {
            return false;
        }
        own = Grown(content, margin);
    }
    float size = 0.0f;
    for (size_t i = 0; i < 3; i++) {
        const float half = (own.high[i] - own.low[i]) * 0.5f;
        size += half * half;
    }
    if (size < *smallest) {
        *smallest = size;
        *found = area;
    }
    return true;
}

void PS4_SYSV_ABI OnFindNearest(u64 area, const std::array<float, 4>* place, float* nearest,
                                u64* found) {
    bool has_child = false;
    ForEachChild(area, [&](u64 child) {
        OnFindNearest(child, place, nearest, found);
        has_child = true;
    });
    if (has_child || Read<u8>(area + StandIn) != 0) {
        return;
    }
    const Box box = WithFileMargin(area, WorldBox);
    float distance = 0.0f;
    for (size_t i = 0; i < 3; i++) {
        const float outside = std::max({box.low[i] - (*place)[i], (*place)[i] - box.high[i], 0.0f});
        distance += outside * outside;
    }
    if (distance < *nearest) {
        *nearest = distance;
        *found = area;
    }
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    g_margin_scale = GamePatches::AreaMarginScale();
    if (g_margin_scale == 1.0f) {
        return;
    }
    g_module_base = module_base;
    if (!Hooks::Hooked(Hooks::Replace(module_base, FindSmallest, c, capacity,
                                      reinterpret_cast<const void*>(&OnFindSmallest))) ||
        !Hooks::Hooked(Hooks::Replace(module_base, FindNearest, c, capacity,
                                      reinterpret_cast<const void*>(&OnFindNearest)))) {
        LOG_ERROR(Render_Vulkan, "GR2port: the search for the player's area is not the expected "
                                 "code");
    }
}

} // namespace Gr2Port::PlayerArea
