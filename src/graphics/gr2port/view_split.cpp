// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#include "common/logging/log.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/view_split.h"

namespace Gr2Port::ViewSplit {

namespace {

// FUN_014df0d0(system, node, first, count) tests node's children [first, first + count) and, for
// each in view, its items (FUN_014de770) and its own children (by calling itself). A child writes
// only its own fields and its items', and reads its parent's, which are set before the walk.
constexpr Hooks::Entry Walk{0x14df0d0, 6, Hooks::FramePrologue};
// The scene build's jobs that walk: `calcViewable` walks ~30 of a model set's children,
// `CalcViewableModelSet` walks whole model sets. Nothing in them reads what the walk wrote.
constexpr std::array<Hooks::Entry, 2> Jobs{{
    {0x17c5d50, 6, Hooks::FramePrologueR14},
    {0x17c5c70, 6, Hooks::FramePrologue},
}};
// Children per part. A model set's child with its subtree takes ~10 us.
constexpr u32 Part = 8;

using WalkFunction = void PS4_SYSV_ABI (*)(u64 system, u64 node, u32 first, u32 count);
using JobFunction = void PS4_SYSV_ABI (*)(u64 block, u64 task);

// A part of a walk; left counts the parts its walk still waits for, or is null when the walk
// runs in a job, which takes parts until none is left before it ends.
struct Unit {
    u64 system;
    u64 node;
    u32 first;
    u32 count;
    std::atomic<u32>* left;
};

WalkFunction g_walk = nullptr;
std::array<JobFunction, 2> g_jobs{};
std::mutex g_mutex;
std::vector<Unit> g_units;
std::atomic<size_t> g_queued{0};
thread_local bool t_in_job = false;

void PS4_SYSV_ABI Walked(u64 system, u64 node, u32 first, u32 count);

// Runs the newest part not taken yet; false when there is none.
bool RunPart() {
    if (g_queued.load(std::memory_order_relaxed) == 0) {
        return false;
    }
    Unit unit;
    {
        std::scoped_lock lock{g_mutex};
        if (g_units.empty()) {
            return false;
        }
        unit = g_units.back();
        g_units.pop_back();
        g_queued.store(g_units.size(), std::memory_order_relaxed);
    }
    // A part a walk waits for ends with all of its own parts.
    const bool in_job = t_in_job;
    t_in_job = in_job && unit.left == nullptr;
    Walked(unit.system, unit.node, unit.first, unit.count);
    t_in_job = in_job;
    if (unit.left != nullptr) {
        unit.left->fetch_sub(1, std::memory_order_release);
    }
    return true;
}

void PS4_SYSV_ABI Walked(u64 system, u64 node, u32 first, u32 count) {
    if (count <= Part) {
        Core::Recompiled::Call(g_walk, system, node, first, count);
        return;
    }
    // The parts after the first go to any thread that walks; this one walks the first.
    const u32 parts = (count - 1) / Part;
    std::atomic<u32> left{parts};
    const bool wait = !t_in_job;
    {
        std::scoped_lock lock{g_mutex};
        for (u32 i = parts; i >= 1; --i) {
            const u32 start = i * Part;
            g_units.push_back({system, node, first + start, std::min(Part, count - start),
                               wait ? &left : nullptr});
        }
        g_queued.store(g_units.size(), std::memory_order_relaxed);
    }
    Core::Recompiled::Call(g_walk, system, node, first, Part);
    while (wait && left.load(std::memory_order_acquire) != 0) {
        if (!RunPart()) {
            std::this_thread::yield();
        }
    }
}

template <size_t K>
void PS4_SYSV_ABI RunJob(u64 block, u64 task) {
    t_in_job = true;
    Core::Recompiled::Call(g_jobs[K], block, task);
    while (RunPart()) {
    }
    t_in_job = false;
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    g_units.reserve(1024);
    const std::array<const void*, 2> jobs{reinterpret_cast<const void*>(&RunJob<0>),
                                          reinterpret_cast<const void*>(&RunJob<1>)};
    for (size_t k = 0; k < Jobs.size(); ++k) {
        const void* original = nullptr;
        if (!Hooks::Hooked(Hooks::Replace(module_base, Jobs[k], c, capacity, jobs[k], &original))) {
            LOG_ERROR(Render_Vulkan,
                      "GR2port: the jobs of what is in view are not the expected code");
            return;
        }
        g_jobs[k] = reinterpret_cast<JobFunction>(const_cast<void*>(original));
    }
    const void* walk = nullptr;
    if (!Hooks::Hooked(Hooks::Replace(module_base, Walk, c, capacity,
                                      reinterpret_cast<const void*>(&Walked), &walk))) {
        LOG_ERROR(Render_Vulkan, "GR2port: the walk of what is in view is not the expected code");
        return;
    }
    g_walk = reinterpret_cast<WalkFunction>(const_cast<void*>(walk));
}

} // namespace Gr2Port::ViewSplit
