// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <optional>
#include <span>
#include <vector>

#include "common/types.h"
#include "core/file_sys/ifile.h"

// The PSARC format of the game's archives: the table of contents and the blocks of the members.
namespace PromptPacks {

constexpr u64 HeaderSize = 32;
constexpr u64 EntrySize = 30;

/// The parts of a PSARC header the packs use. All header fields are big-endian.
struct Toc {
    u64 length{};
    u64 entry_count{};
    u64 block_size{};
    u64 width{}; // Bytes per block-size slot.
    u64 table_offset{};
    u64 block_count{};
};

struct Entry {
    u64 block{};
    u64 length{};
    u64 offset{};
};

/// Reads, or writes, a big-endian number of count bytes.
u64 ReadBe(const u8* bytes, u64 count);
void WriteBe(u8* bytes, u64 count, u64 value);

/// The blocks a member of length takes.
u64 BlockCount(u64 length, u64 block_size);

/// Fills dst from offset in file. False when the file ends before.
bool ReadAt(Core::FileSys::IFile& file, u64 offset, std::span<u8> dst);

/// Reads the header, and into toc_bytes the whole table of contents with the header before it.
/// Nothing when file is not an archive the packs can patch.
std::optional<Toc> ReadToc(Core::FileSys::IFile& file, std::vector<u8>& toc_bytes);

/// The bytes of an entry in the table of contents, and the entry they hold.
u8* EntryBytes(std::vector<u8>& toc_bytes, u64 index);
Entry ReadEntry(std::vector<u8>& toc_bytes, u64 index);

/// The slot in the table of contents that holds a block's stored size.
u8* BlockSlot(std::vector<u8>& toc_bytes, const Toc& toc, u64 block);

/// Reads an entry's member.
/// A block is raw when its stored size is 0 (block_size bytes) or its own length, else zlib.
std::optional<std::vector<u8>> ReadMember(Core::FileSys::IFile& file, const Toc& toc,
                                          std::vector<u8>& toc_bytes, const Entry& entry);

/// Whether any block of any entry is a zlib stream. Some archives store every block raw.
bool HasZlibBlocks(std::vector<u8>& toc_bytes, const Toc& toc);

/// Appends the member in block_size pieces and fills its block-size slots. A piece is stored raw
/// unless compress is set and zlib shrinks it.
void AppendBlocks(std::span<const u8> member, const Toc& toc, std::vector<u8>& toc_bytes,
                  u64 first_block, bool compress, std::vector<u8>& data);

} // namespace PromptPacks
