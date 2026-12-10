// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#include "common/logging/log.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/pool_chunks.h"
#include "graphics/gr2port/render_entries.h"

namespace Gr2Port::RenderEntries {

namespace {

// FUN_017b91a0(job, task): job +0x08 the scene, +0x10 the bin count, +0x20 the bins' first
// entries (count + 1 of them). Task i builds bins i, i + 20, ... through FUN_0141dca0.
constexpr Hooks::Entry Task{0x17b91a0, 6, Hooks::FramePrologue};
// FUN_01421f60 queues the 20 tasks ("RenderScene2", `mov ecx, 0x14` at 0x142a233).
constexpr u32 Tasks = 20;
constexpr size_t JobSize = 0x38;
constexpr size_t Scene = 0x08;
constexpr size_t BinCount = 0x10;

using TaskFunction = void PS4_SYSV_ABI (*)(u64 job, u32 task);

// One frame's tasks share the next bin to take; the last task to end frees the batch.
struct Batch {
    u64 job = 0;
    std::atomic<u32> next{0};
    u32 ended = 0;
};

TaskFunction g_original = nullptr;
std::mutex g_mutex;
std::vector<std::unique_ptr<Batch>> g_batches;

Batch& Join(u64 job) {
    std::scoped_lock lock{g_mutex};
    Batch* idle = nullptr;
    for (const auto& batch : g_batches) {
        if (batch->job == job) {
            return *batch;
        }
        if (batch->job == 0 && idle == nullptr) {
            idle = batch.get();
        }
    }
    if (idle == nullptr) {
        idle = g_batches.emplace_back(std::make_unique<Batch>()).get();
    }
    idle->job = job;
    idle->next.store(0, std::memory_order_relaxed);
    idle->ended = 0;
    return *idle;
}

void PS4_SYSV_ABI RunTask(u64 job, u32) {
    Batch& batch = Join(job);
    // The scene is the view whose pools the entries of the bins take their room from.
    PoolChunks::Begin(*reinterpret_cast<const u64*>(job + Scene));
    const u32 bins = *reinterpret_cast<const u32*>(job + BinCount);
    // A copy of the job that ends after one bin: the game's task then builds just that bin.
    alignas(16) std::array<u8, JobSize> one;
    std::memcpy(one.data(), reinterpret_cast<const void*>(job), JobSize);
    for (u32 bin = batch.next.fetch_add(1, std::memory_order_relaxed); bin < bins;
         bin = batch.next.fetch_add(1, std::memory_order_relaxed)) {
        const u32 end = bin + 1;
        std::memcpy(one.data() + BinCount, &end, sizeof(end));
        Core::Recompiled::Call(g_original, reinterpret_cast<u64>(one.data()), bin);
    }
    PoolChunks::End();
    std::scoped_lock lock{g_mutex};
    if (++batch.ended == Tasks) {
        batch.job = 0;
    }
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    const void* original = nullptr;
    if (!Hooks::Hooked(Hooks::Replace(module_base, Task, c, capacity,
                                      reinterpret_cast<const void*>(&RunTask), &original))) {
        LOG_ERROR(Render_Vulkan, "GR2port: the render entry task is not the expected code");
        return;
    }
    g_original = reinterpret_cast<TaskFunction>(const_cast<void*>(original));
}

} // namespace Gr2Port::RenderEntries
