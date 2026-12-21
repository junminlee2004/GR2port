// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <chrono>

#include "common/types.h"

#ifdef _WIN64
#include <windows.h>
#elif !defined(__ANDROID__)
#include <mutex>
#endif

namespace Libraries::Kernel {

class TimedMutex {
public:
    TimedMutex();
    ~TimedMutex();

    void lock();
    bool try_lock();

    void unlock();

    template <class Rep, class Period>
    bool try_lock_for(const std::chrono::duration<Rep, Period>& rel_time) {
#if defined(_WIN64) || defined(__ANDROID__)
        constexpr auto zero = std::chrono::duration<Rep, Period>::zero();
        const auto now = std::chrono::steady_clock::now();

        std::chrono::steady_clock::time_point abs_time = now;
        if (rel_time > zero) {
            constexpr auto max = (std::chrono::steady_clock::time_point::max)();
            if (abs_time < max - rel_time) {
                abs_time += rel_time;
            } else {
                abs_time = max;
            }
        }

        return try_lock_until(abs_time);
#else
        return mtx.try_lock_for(rel_time);
#endif
    }

    template <class Clock, class Duration>
    bool try_lock_until(const std::chrono::time_point<Clock, Duration>& abs_time) {
#if defined(_WIN64) || defined(__ANDROID__)
        for (;;) {
            const auto now = Clock::now();
            if (abs_time <= now) {
                return try_lock();
            }

            if (state.exchange(Waited, std::memory_order_acquire) == Free) {
                return true;
            }
#ifdef _WIN64
            const auto rel_ms = std::chrono::ceil<std::chrono::milliseconds>(abs_time - now);
            WaitForSingleObjectEx(unlocked, static_cast<u64>(rel_ms.count()), true);
#else
            WaitUnlocked(std::chrono::ceil<std::chrono::microseconds>(abs_time - now).count());
#endif
        }
#else
        return mtx.try_lock_until(abs_time);
#endif
    }

private:
#if defined(_WIN64) || defined(__ANDROID__)
    enum : u32 { Free, Held, Waited };

    // The lock lives in state, so only a thread that has to block enters the kernel.
    std::atomic<u32> state{Free};
#ifdef _WIN64
    HANDLE unlocked;
#else
    // Bionic's condition variables enter the kernel on every notify, which std::timed_mutex does
    // on every unlock, so Android keeps the lock in state as well. Sleeps while state is Waited,
    // for at most timeout_us when it is not negative.
    void WaitUnlocked(s64 timeout_us);
#endif
#else
    std::timed_mutex mtx;
#endif
};

} // namespace Libraries::Kernel
