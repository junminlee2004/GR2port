// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <atomic>

#include "common/types.h"

namespace Gr2Port {

/// A table of entries from index 0 that grows by chunks of ChunkEntries. Its owner grows it under
/// its own lock; chunks and the lists of them stay until the process ends, so any thread reads an
/// entry below Size() without the lock.
template <typename T, u32 ChunkEntries>
class GrowableTable {
public:
    /// Owner's lock: makes the entries below count.
    void Grow(u32 count) {
        const u32 made = size.load(std::memory_order_relaxed) / ChunkEntries;
        const u32 chunks = (count + ChunkEntries - 1) / ChunkEntries;
        if (chunks <= made) {
            return;
        }
        Chunk** list = chunks_list.load(std::memory_order_relaxed);
        if (chunks > room) {
            room = std::max(chunks, room * 2);
            Chunk** const larger = new Chunk* [room] {};
            std::copy_n(list, made, larger);
            list = larger;
        }
        for (u32 chunk = made; chunk < chunks; chunk++) {
            list[chunk] = new Chunk{};
        }
        chunks_list.store(list, std::memory_order_release);
        size.store(chunks * ChunkEntries, std::memory_order_release);
    }

    /// The entries made.
    u32 Size() const {
        return size.load(std::memory_order_acquire);
    }

    /// An entry below Size().
    T& operator[](u32 index) const {
        return (*chunks_list.load(
            std::memory_order_acquire)[index / ChunkEntries])[index % ChunkEntries];
    }

private:
    using Chunk = std::array<T, ChunkEntries>;
    std::atomic<Chunk**> chunks_list{nullptr};
    std::atomic<u32> size{0};
    u32 room = 0;
};

} // namespace Gr2Port
