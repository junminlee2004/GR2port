// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include "mutex.h"

#include "common/assert.h"

#ifdef __ANDROID__
#include <ctime>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace Libraries::Kernel {

TimedMutex::TimedMutex() {
#ifdef _WIN64
    unlocked = CreateEvent(nullptr, false, false, nullptr);
    ASSERT(unlocked);
#endif
}

TimedMutex::~TimedMutex() {
#ifdef _WIN64
    CloseHandle(unlocked);
#endif
}

void TimedMutex::lock() {
#if defined(_WIN64) || defined(__ANDROID__)
    u32 expected = Free;
    if (state.compare_exchange_strong(expected, Held, std::memory_order_acquire,
                                      std::memory_order_relaxed)) {
        return;
    }
    while (state.exchange(Waited, std::memory_order_acquire) != Free) {
#ifdef _WIN64
        WaitForSingleObjectEx(unlocked, INFINITE, true);
#else
        WaitUnlocked(-1);
#endif
    }
#else
    mtx.lock();
#endif
}

bool TimedMutex::try_lock() {
#if defined(_WIN64) || defined(__ANDROID__)
    u32 expected = Free;
    return state.load(std::memory_order_relaxed) == Free &&
           state.compare_exchange_strong(expected, Held, std::memory_order_acquire,
                                         std::memory_order_relaxed);
#else
    return mtx.try_lock();
#endif
}

void TimedMutex::unlock() {
#if defined(_WIN64) || defined(__ANDROID__)
    if (state.exchange(Free, std::memory_order_release) == Waited) {
#ifdef _WIN64
        SetEvent(unlocked);
#else
        syscall(SYS_futex, reinterpret_cast<u32*>(&state), FUTEX_WAKE_PRIVATE, 1, nullptr, nullptr,
                0);
#endif
    }
#else
    mtx.unlock();
#endif
}

#ifdef __ANDROID__
void TimedMutex::WaitUnlocked(s64 timeout_us) {
    timespec timeout{};
    if (timeout_us >= 0) {
        timeout.tv_sec = timeout_us / 1000000;
        timeout.tv_nsec = timeout_us % 1000000 * 1000;
    }
    syscall(SYS_futex, reinterpret_cast<u32*>(&state), FUTEX_WAIT_PRIVATE, Waited,
            timeout_us >= 0 ? &timeout : nullptr, nullptr, 0);
}
#endif

} // namespace Libraries::Kernel
