// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "common/logging/log.h"
#include "core/libraries/kernel/threads.h"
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
// The longest a state rests between two collections.
constexpr Clock::duration Rest = std::chrono::seconds{1};

// FUN_0151c0b0(table) frees the loaded entries of the resource table that nothing uses: the count
// of chains is at +8, their array at +0x10, the lock at +0x20 and the mark of a sweep under way at
// +0x48. An entry's users are at +0x1c, its state at +0x20, the next entry of its chain at +0x30
// and its flags at +0x98.
constexpr Hooks::Entry Sweep{0x151c0b0, 6, Hooks::FramePrologue};
constexpr u32 Loaded = 4;
constexpr u32 Kept = 2;
// How many entries ahead the walk of the table fetches.
constexpr size_t Ahead = 12;

using CollectorFunction = u64 PS4_SYSV_ABI (*)(u64 state, u32 what, s32 data);
using SweepFunction = u64 PS4_SYSV_ABI (*)(u64 table);

// Runs average 30 a second: due moves one period per run and stays within a period behind, so
// every frame below 30 FPS runs, and one that takes two periods finds a second run due.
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
    // When the rest after a finished collection ends.
    Clock::time_point rest_end{};
};

CollectorFunction g_collector = nullptr;
SweepFunction g_sweep = nullptr;
// Whether the frame rate is below 30 FPS, where the collector steps once for each PS4 frame a frame
// takes, up to two, as the game's scripts do.
bool g_two_steps = false;
std::mutex g_mutex;
std::unordered_map<u64, State> g_states;
u32 g_steps = 0;
std::mutex g_order_mutex;
// The table's entries in the order of its last walk.
std::vector<u64> g_order;

template <typename T>
T Read(u64 address) {
    return *reinterpret_cast<const T*>(address);
}

u64 BytesInUse(u64 global) {
    return Read<u64>(global + TotalBytes) + Read<u64>(global + Debt);
}

// Whether a step ended its collection.
bool Finished(u64 result) {
    return static_cast<u32>(result) == 1;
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
        const auto now = Clock::now();
        if ((now < state.rest_end || !state.schedule.Take(now)) &&
            allocated < static_cast<u64>(std::max(data, 0)) * 1024) {
            return 0;
        }
    }
    u64 result = Core::Recompiled::Call(g_collector, lua, what, data);
    if (g_two_steps && !Finished(result)) {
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
    State& state = g_states[global];
    state.bytes = BytesInUse(global);
    state.rest_end = Finished(result) ? Clock::now() + Rest : Clock::time_point{};
    // A closed state stops stepping; its entry goes once it is two rests overdue.
    if (++g_steps % 4096 == 0) {
        const Clock::time_point old = Clock::now() - 2 * Rest;
        std::erase_if(g_states, [&](const auto& entry) { return entry.second.schedule.due < old; });
    }
    return result;
}

// Whether the table has an entry the sweep frees. The entries lie all over memory, but in nearly
// the same order as in the last walk, which tells the ones to fetch ahead.
bool HasUnused(u64 table) {
    std::scoped_lock lk{g_order_mutex};
    const u32 chains = Read<u32>(table + 8);
    const u64 heads = Read<u64>(table + 0x10);
    size_t place = 0;
    for (u32 chain = 0; chain < chains; ++chain) {
        for (u64 entry = Read<u64>(heads + chain * sizeof(u64)); entry != 0;
             entry = Read<u64>(entry + 0x30)) {
            if (place + Ahead < g_order.size()) {
                __builtin_prefetch(reinterpret_cast<const void*>(g_order[place + Ahead] + 0x20));
            }
            if (place == g_order.size()) {
                g_order.push_back(entry);
            } else if (g_order[place] != entry) {
                g_order[place] = entry;
            }
            ++place;
            if (Read<u32>(entry + 0x20) == Loaded && Read<s32>(entry + 0x1c) < 1 &&
                (Read<u8>(entry + 0x98) & Kept) == 0) {
                return true;
            }
        }
    }
    g_order.resize(place);
    return false;
}

u64 PS4_SYSV_ABI SweepTable(u64 table) {
    auto* const lock = reinterpret_cast<Libraries::Kernel::PthreadMutexT*>(table + 0x20);
    if (Libraries::Kernel::posix_pthread_mutex_lock(lock) != 0) {
        return Core::Recompiled::Call(g_sweep, table);
    }
    const bool unused = HasUnused(table);
    Libraries::Kernel::posix_pthread_mutex_unlock(lock);
    if (unused) {
        return Core::Recompiled::Call(g_sweep, table);
    }
    std::atomic_ref{*reinterpret_cast<u32*>(table + 0x48)}.store(0);
    return 0;
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    g_two_steps = Settings::Get().game.frame_rate < 30;
    if (!Hooks::Replace(module_base, Collector, c, capacity, &Collect, g_collector)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the script collector is not the expected code");
    }
    if (!Hooks::Replace(module_base, Sweep, c, capacity, &SweepTable, g_sweep)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the resource table's sweep is not the expected code");
    }
}

} // namespace Gr2Port::UpkeepRate
