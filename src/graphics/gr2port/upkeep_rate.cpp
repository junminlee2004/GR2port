// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <chrono>
#include <mutex>
#include <unordered_map>

#include "common/logging/log.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/upkeep_rate.h"

namespace Gr2Port::UpkeepRate {

namespace {

using Clock = std::chrono::steady_clock;

// One PS4 frame.
constexpr Clock::duration Period = std::chrono::microseconds{33333};

// FUN_00784250 = lua_gc(L, what, data). What 5 steps the collector by data KB of work; the game
// stops the automatic collector and steps each state once a frame (FUN_017e1fc0, FUN_015e5a50).
constexpr Hooks::Entry Collector{0x784250, 6, Hooks::FramePrologue};
constexpr u32 Step = 5;
// The lua_State's global_State; there, the bytes counted and the debt, which add up to the bytes in
// use.
constexpr u64 GlobalState = 0x18;
constexpr u64 TotalBytes = 0x10;
constexpr u64 Debt = 0x18;

// FUN_0151c0b0(table), queued once a frame: frees the table's unused entries, then clears the busy
// flag that keeps a second sweep from being queued.
constexpr Hooks::Entry Sweep{0x151c0b0, 6, Hooks::FramePrologue};
constexpr u64 SweepBusy = 0x48;

using CollectorFunction = u64 PS4_SYSV_ABI (*)(u64 state, u32 what, s32 data);
using SweepFunction = void PS4_SYSV_ABI (*)(u64 table);

// A fixed-rate schedule: due moves one period per run and never falls more than a period behind,
// so runs average 30 a second above 30 frames and happen every frame below. A frame below 30 FPS
// that takes two periods finds a second run due.
struct Schedule {
    Clock::time_point due{};

    bool Take(Clock::time_point now) {
        if (now < due) {
            return false;
        }
        due = std::max(due + Period, now - Period);
        return true;
    }
};

struct State {
    Schedule schedule;
    u64 bytes = 0;
};

CollectorFunction g_collector = nullptr;
SweepFunction g_sweep = nullptr;
// Whether the frame rate is below 30 FPS, where the collector steps once for each PS4 frame a frame
// takes, up to two, as the game's scripts do.
bool g_two_steps = false;
std::mutex g_mutex;
std::unordered_map<u64, State> g_states;
u32 g_steps = 0;
Schedule g_sweeps;
std::mutex g_sweep_mutex;

template <typename T>
T Read(u64 address) {
    return *reinterpret_cast<const T*>(address);
}

u64 BytesInUse(u64 global) {
    return Read<u64>(global + TotalBytes) + Read<u64>(global + Debt);
}

u64 PS4_SYSV_ABI Collect(u64 lua, u32 what, s32 data) {
    if (what != Step) {
        return Core::Recompiled::Call(g_collector, lua, what, data);
    }
    const u64 global = Read<u64>(lua + GlobalState);
    const u64 bytes = BytesInUse(global);
    {
        std::scoped_lock lk{g_mutex};
        State& state = g_states[global];
        const u64 allocated = bytes > state.bytes ? bytes - state.bytes : 0;
        if (!state.schedule.Take(Clock::now()) &&
            allocated < static_cast<u64>(std::max(data, 0)) * 1024) {
            return 0;
        }
    }
    u64 result = Core::Recompiled::Call(g_collector, lua, what, data);
    if (g_two_steps) {
        bool again;
        {
            std::scoped_lock lk{g_mutex};
            again = g_states[global].schedule.Take(Clock::now());
        }
        if (again) {
            result = Core::Recompiled::Call(g_collector, lua, what, data);
        }
    }
    std::scoped_lock lk{g_mutex};
    g_states[global].bytes = BytesInUse(global);
    // A closed state stops stepping; its entry goes once it is a second overdue.
    if (++g_steps % 4096 == 0) {
        const Clock::time_point old = Clock::now() - std::chrono::seconds{1};
        std::erase_if(g_states, [&](const auto& entry) { return entry.second.schedule.due < old; });
    }
    return result;
}

void PS4_SYSV_ABI Swept(u64 table) {
    bool run;
    {
        std::scoped_lock lk{g_sweep_mutex};
        run = g_sweeps.Take(Clock::now());
    }
    if (run) {
        Core::Recompiled::Call(g_sweep, table);
        return;
    }
    __atomic_store_n(reinterpret_cast<s32*>(table + SweepBusy), 0, __ATOMIC_SEQ_CST);
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    g_two_steps = Settings::Get().game.frame_rate < 30;
    const void* collector = nullptr;
    if (!Hooks::Hooked(Hooks::Replace(module_base, Collector, c, capacity,
                                      reinterpret_cast<const void*>(&Collect), &collector))) {
        LOG_ERROR(Render_Vulkan, "GR2port: the script collector is not the expected code");
        return;
    }
    g_collector = reinterpret_cast<CollectorFunction>(const_cast<void*>(collector));
    const void* sweep = nullptr;
    if (!Hooks::Hooked(Hooks::Replace(module_base, Sweep, c, capacity,
                                      reinterpret_cast<const void*>(&Swept), &sweep))) {
        LOG_ERROR(Render_Vulkan, "GR2port: the resource table sweep is not the expected code");
        return;
    }
    g_sweep = reinterpret_cast<SweepFunction>(const_cast<void*>(sweep));
}

} // namespace Gr2Port::UpkeepRate
