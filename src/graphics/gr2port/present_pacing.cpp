// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

#include "common/thread.h"
#include "graphics/gr2port/device_lost.h"
#include "graphics/gr2port/frame_generation.h"
#include "graphics/gr2port/low_latency.h"
#include "graphics/gr2port/present_pacing.h"
#include "graphics/gr2port/swapchain.h"
#include "graphics/gr2port/vblank.h"

namespace Gr2Port::FrameGeneration {

namespace {

using Clock = std::chrono::steady_clock;

// The longest wait between a frame's two presents: half a frame at 20 fps.
constexpr Clock::duration MaxHalfFrame = std::chrono::milliseconds{25};

const Device* g_device = nullptr;
u32 g_frame_rate = 30;
// The game's frame time, from the generated presents, which the render thread reads.
std::atomic<Clock::rep> g_interval{};
Clock::time_point g_last_present{};
// Render thread: the frame's presents are timed (Swapchain::Timed); the time from its first present
// to its second, and the share of the frame's motion Motion Warp goes on by.
bool g_timed = false;
Clock::duration g_offset{};
float g_share = 0.5f;

Clock::duration Interval() {
    return Clock::duration{g_interval.load(std::memory_order_relaxed)};
}

// Takes the time of a frame's first present into the game's frame time. A sample counts at most
// twice or half the time so far, so that a pause or a hitch moves it only a little.
void ObserveFrame(Clock::time_point presented) {
    if (g_last_present != Clock::time_point{}) {
        const Clock::duration frame =
            std::chrono::duration_cast<Clock::duration>(std::chrono::seconds{1}) / g_frame_rate;
        const Clock::duration interval = Interval();
        const Clock::duration sample =
            std::clamp(presented - g_last_present, interval / 2, interval * 2);
        g_interval.store(std::max(interval + (sample - interval) / 8, frame).count(),
                         std::memory_order_relaxed);
    }
    g_last_present = presented;
}

} // namespace

void StartPacing(const Device& device, u32 frame_rate) {
    g_device = &device;
    g_frame_rate = frame_rate;
    g_interval.store(
        (std::chrono::duration_cast<Clock::duration>(std::chrono::seconds{1}) / g_frame_rate)
            .count(),
        std::memory_order_relaxed);
}

void PlanPresents() {
    const Clock::duration interval = Interval();
    g_offset = interval / 2;
    g_share = 0.5f;
    const double rate = Vblank::RefreshRate();
    if (!g_timed || rate <= 0.0 || interval <= Clock::duration::zero()) {
        return;
    }
    const auto refresh =
        std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>{1.0 / rate});
    const Clock::rep refreshes = std::max<Clock::rep>((g_offset + refresh / 2) / refresh, 1);
    g_offset = refresh * refreshes;
    g_share =
        std::min(static_cast<float>(g_offset.count()) / static_cast<float>(interval.count()), 1.0f);
}

float MotionShare() {
    return g_share;
}

void SetTimed(bool timed) {
    g_timed = timed;
}

void WaitHalfFrame(Clock::time_point presented) {
    ObserveFrame(presented);
    const Clock::duration wait = presented + std::min(Interval() / 2, MaxHalfFrame) - Clock::now();
    if (wait > Clock::duration::zero()) {
        Common::AccurateSleep(std::chrono::duration_cast<std::chrono::nanoseconds>(wait), nullptr,
                              false);
    }
}

namespace {

// A frame whose two presents the thread of the paced presents makes.
struct PacedFrame {
    Swapchain* swapchain = nullptr;
    vk::Fence done;
    u32 generated = 0;
    u32 index = 0;
    u64 low_latency = 0;
    bool reflex = false;
    bool generated_first = true;
    // Timed: the second present shows offset after the first.
    bool timed = false;
    Clock::duration offset{};
};

std::mutex g_paced_mutex;
std::condition_variable g_paced_moved;
// The frames handed over whose presents are not done, the oldest first.
std::deque<PacedFrame> g_paced;
// The frames handed over, and those of them whose fence the thread has waited for.
u64 g_handed = 0;
u64 g_fences_waited = 0;
// A present found that the swapchain needs creating.
bool g_paced_stale = false;

void PresentPaced() {
    Common::SetCurrentThreadName("GR2port Paced");
    for (;;) {
        PacedFrame frame;
        {
            std::unique_lock lock{g_paced_mutex};
            g_paced_moved.wait(lock, [] { return !g_paced.empty(); });
            frame = g_paced.front();
        }
        DeviceLost::Check(
            *g_device,
            g_device->device.waitForFences(frame.done, true, UINT64_MAX, g_device->dispatch),
            "the wait for the generated frame");
        const Clock::time_point shown = Clock::now();
        {
            std::scoped_lock lock{g_paced_mutex};
            g_fences_waited++;
        }
        g_paced_moved.notify_all();
        const u32 first = frame.generated_first ? frame.generated : frame.index;
        const u32 second = frame.generated_first ? frame.index : frame.generated;
        // Timed, both images go now, the second to show offset after the first; else the second
        // waits half a frame.
        const Clock::time_point first_shown =
            frame.timed ? frame.swapchain->NextShown(shown) : Clock::time_point{};
        LowLatency::BeforePresent(frame.low_latency);
        bool current = frame.swapchain->PresentPaced(first, frame.reflex ? frame.low_latency : 0);
        LowLatency::AfterPresent(frame.low_latency);
        Clock::time_point show_at{};
        if (frame.timed) {
            ObserveFrame(shown);
            // A refresh's leeway: the image shows at the first refresh at or after its time.
            show_at = first_shown + frame.offset - frame.swapchain->Refresh() / 2;
        } else {
            WaitHalfFrame(shown);
        }
        current = frame.swapchain->PresentPaced(second, 0, show_at) && current;
        {
            std::scoped_lock lock{g_paced_mutex};
            g_paced.pop_front();
            g_paced_stale = g_paced_stale || !current;
        }
        g_paced_moved.notify_all();
    }
}

} // namespace

void HandPresents(Swapchain& swapchain, vk::Fence done, u32 generated, u32 index, u64 low_latency,
                  bool reflex) {
    static std::once_flag started;
    std::call_once(started, [] { std::thread(PresentPaced).detach(); });
    {
        std::scoped_lock lock{g_paced_mutex};
        g_paced.push_back({
            .swapchain = &swapchain,
            .done = done,
            .generated = generated,
            .index = index,
            .low_latency = low_latency,
            .reflex = reflex,
            .generated_first = GeneratedFirst(),
            .timed = g_timed,
            .offset = g_offset,
        });
        g_handed++;
    }
    g_paced_moved.notify_all();
}

bool WaitPresents(u32 kept) {
    std::unique_lock lock{g_paced_mutex};
    g_paced_moved.wait(
        lock, [kept] { return kept == 0 ? g_paced.empty() : g_fences_waited + kept >= g_handed; });
    return !std::exchange(g_paced_stale, false);
}

} // namespace Gr2Port::FrameGeneration
