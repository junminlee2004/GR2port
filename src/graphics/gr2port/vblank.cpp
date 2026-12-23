// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <cmath>

#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/vblank.h"

namespace Gr2Port::Vblank {

namespace {

// How far the monitor's rate may be from the frame rate's, as a share of it, for the vblank to
// follow the monitor. The game then runs that much slower or faster.
constexpr double Tolerance = 0.01;

// How much faster than the monitor the vblank runs where the monitor shows each frame once and the
// game waits for its renderer, so that the refreshes pace the game. At the monitor's own rate the
// two clocks drift, and each time the game falls a frame behind, a frame shows twice.
constexpr double Lead = 0.01;

// The game's own frame rate. Above it the game waits for its renderer, but no longer than one
// frame at this rate.
constexpr u32 OwnRate = 30;

std::atomic<double> g_refresh_rate{0.0};
std::atomic<bool> g_synced{false};
std::atomic<bool> g_two_presents{false};

} // namespace

void SetRefreshRate(double rate) {
    g_refresh_rate.store(rate, std::memory_order_relaxed);
}

double RefreshRate() {
    return g_refresh_rate.load(std::memory_order_relaxed);
}

void SetSynced(bool synced) {
    g_synced.store(synced, std::memory_order_relaxed);
}

void SetTwoPresents(bool two) {
    g_two_presents.store(two, std::memory_order_relaxed);
}

u32 FrameRate(u32 frame_rate) {
    // Two presents a frame leave the renderer 30 frames a second, and a faster game, which waits
    // for it one 30 fps frame at most, makes frames that are never drawn. At its own 30 fps the
    // game flips at every other vblank, which keeps its rate.
    static const bool faster = Settings::Get().game.frame_rate > OwnRate;
    const double refresh = g_refresh_rate.load(std::memory_order_relaxed);
    if (faster && g_synced.load(std::memory_order_relaxed) &&
        g_two_presents.load(std::memory_order_relaxed) && refresh > 0.0 &&
        refresh / 2.0 <= OwnRate * (1.0 + Tolerance)) {
        return std::min(frame_rate, OwnRate);
    }
    return frame_rate;
}

std::chrono::nanoseconds Period(u32 frame_rate) {
    double rate = FrameRate(frame_rate);
    const double refresh = g_refresh_rate.load(std::memory_order_relaxed);
    if (g_synced.load(std::memory_order_relaxed) && refresh > 0.0) {
        // The monitor shows a frame for a whole number of refreshes, or a whole number of frames
        // fall in one refresh.
        const double followed = refresh >= rate ? refresh / std::round(refresh / rate)
                                                : refresh * std::round(rate / refresh);
        if (std::abs(followed - rate) <= rate * Tolerance) {
            static const bool waits_for_renderer = Settings::Get().game.frame_rate > 30;
            rate = followed == refresh && waits_for_renderer ? refresh * (1.0 + Lead) : followed;
        }
    }
    return std::chrono::nanoseconds{std::llround(1e9 / rate)};
}

} // namespace Gr2Port::Vblank
