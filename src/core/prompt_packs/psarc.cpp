// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cstring>

#include <zlib.h>

#include "common/types.h"
#include "core/prompt_packs/psarc.h"

namespace PromptPacks {

namespace {

constexpr u32 EncryptedTocFlag = 4;
constexpr u64 MaxTocLength = 64_MB;

} // namespace

u64 ReadBe(const u8* bytes, u64 count) {
    u64 value = 0;
    for (u64 i = 0; i < count; ++i) {
        value = (value << 8) | bytes[i];
    }
    return value;
}

void WriteBe(u8* bytes, u64 count, u64 value) {
    for (u64 i = count; i-- > 0;) {
        bytes[i] = static_cast<u8>(value);
        value >>= 8;
    }
}

u64 BlockCount(u64 length, u64 block_size) {
    return (length + block_size - 1) / block_size;
}

bool ReadAt(Core::FileSys::IFile& file, u64 offset, std::span<u8> dst) {
    if (!file.Seek(static_cast<s64>(offset), Common::FS::SeekOrigin::SetOrigin)) {
        return false;
    }
    u64 done = 0;
    while (done < dst.size()) {
        const s64 got = file.Read(dst.data() + done, dst.size() - done);
        if (got <= 0) {
            return false;
        }
        done += static_cast<u64>(got);
    }
    return true;
}

std::optional<Toc> ReadToc(Core::FileSys::IFile& file, std::vector<u8>& toc_bytes) {
    std::array<u8, HeaderSize> header{};
    if (!ReadAt(file, 0, header) || std::memcmp(header.data(), "PSAR", 4) != 0 ||
        std::memcmp(header.data() + 8, "zlib", 4) != 0) {
        return std::nullopt;
    }
    Toc toc{
        .length = ReadBe(header.data() + 12, 4),
        .entry_count = ReadBe(header.data() + 20, 4),
        .block_size = ReadBe(header.data() + 24, 4),
    };
    const u64 entry_size = ReadBe(header.data() + 16, 4);
    const u64 flags = ReadBe(header.data() + 28, 4);
    if (entry_size != EntrySize || toc.entry_count == 0 || toc.block_size == 0 ||
        (flags & EncryptedTocFlag) != 0) {
        return std::nullopt;
    }
    toc.width = 1;
    while ((u64{1} << (8 * toc.width)) < toc.block_size) {
        ++toc.width;
    }
    toc.table_offset = HeaderSize + toc.entry_count * EntrySize;
    if (toc.length < toc.table_offset || toc.length > MaxTocLength) {
        return std::nullopt;
    }
    toc.block_count = (toc.length - toc.table_offset) / toc.width;
    toc_bytes.resize(toc.length);
    if (!ReadAt(file, 0, toc_bytes)) {
        return std::nullopt;
    }
    return toc;
}

u8* EntryBytes(std::vector<u8>& toc_bytes, u64 index) {
    return toc_bytes.data() + HeaderSize + index * EntrySize;
}

Entry ReadEntry(std::vector<u8>& toc_bytes, u64 index) {
    const u8* bytes = EntryBytes(toc_bytes, index);
    return {
        .block = ReadBe(bytes + 16, 4),
        .length = ReadBe(bytes + 20, 5),
        .offset = ReadBe(bytes + 25, 5),
    };
}

u8* BlockSlot(std::vector<u8>& toc_bytes, const Toc& toc, u64 block) {
    return toc_bytes.data() + toc.table_offset + block * toc.width;
}

std::optional<std::vector<u8>> ReadMember(Core::FileSys::IFile& file, const Toc& toc,
                                          std::vector<u8>& toc_bytes, const Entry& entry) {
    const u64 blocks = BlockCount(entry.length, toc.block_size);
    if (entry.block > toc.block_count || blocks > toc.block_count - entry.block) {
        return std::nullopt;
    }
    std::vector<u8> member(entry.length);
    std::vector<u8> stored;
    u64 offset = entry.offset;
    for (u64 i = 0; i < blocks; ++i) {
        const u64 length = std::min(toc.block_size, entry.length - i * toc.block_size);
        const u64 slot = ReadBe(BlockSlot(toc_bytes, toc, entry.block + i), toc.width);
        stored.resize(slot != 0 ? slot : toc.block_size);
        if (!ReadAt(file, offset, stored)) {
            return std::nullopt;
        }
        u8* dst = member.data() + i * toc.block_size;
        if (stored.size() == length) {
            std::memcpy(dst, stored.data(), length);
        } else {
            uLongf dst_length = static_cast<uLongf>(length);
            if (uncompress(dst, &dst_length, stored.data(), static_cast<uLong>(stored.size())) !=
                    Z_OK ||
                dst_length != length) {
                return std::nullopt;
            }
        }
        offset += stored.size();
    }
    return member;
}

bool HasZlibBlocks(std::vector<u8>& toc_bytes, const Toc& toc) {
    for (u64 index = 0; index < toc.entry_count; ++index) {
        const Entry entry = ReadEntry(toc_bytes, index);
        const u64 blocks = BlockCount(entry.length, toc.block_size);
        if (entry.block > toc.block_count || blocks > toc.block_count - entry.block) {
            continue;
        }
        for (u64 i = 0; i < blocks; ++i) {
            const u64 length = std::min(toc.block_size, entry.length - i * toc.block_size);
            const u64 slot = ReadBe(BlockSlot(toc_bytes, toc, entry.block + i), toc.width);
            if (slot != 0 && slot != length) {
                return true;
            }
        }
    }
    return false;
}

void AppendBlocks(std::span<const u8> member, const Toc& toc, std::vector<u8>& toc_bytes,
                  u64 first_block, bool compress, std::vector<u8>& data) {
    std::vector<u8> packed(compressBound(static_cast<uLong>(toc.block_size)));
    for (u64 i = 0; i < BlockCount(member.size(), toc.block_size); ++i) {
        const u8* piece = member.data() + i * toc.block_size;
        const u64 length = std::min(toc.block_size, member.size() - i * toc.block_size);
        uLongf packed_length = static_cast<uLongf>(packed.size());
        const bool shrunk = compress &&
                            compress2(packed.data(), &packed_length, piece,
                                      static_cast<uLong>(length), Z_DEFAULT_COMPRESSION) == Z_OK &&
                            packed_length < length;
        u64 slot;
        if (shrunk) {
            data.insert(data.end(), packed.data(), packed.data() + packed_length);
            slot = packed_length;
        } else {
            data.insert(data.end(), piece, piece + length);
            slot = length == toc.block_size ? 0 : length;
        }
        WriteBe(BlockSlot(toc_bytes, toc, first_block + i), toc.width, slot);
    }
}

} // namespace PromptPacks
