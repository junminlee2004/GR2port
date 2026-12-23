// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common/types.h"

// A pack of prompt_mods: its manifest, and the deltas that rebuild the members it replaces.
namespace PromptPacks {

/// Code patch addresses are in the address space of the game's GoldHEN patches: the executable's
/// first segment at 0x400000.
constexpr u64 CodeBase = 0x400000;

/// An original member, possibly of another archive, whose bytes a delta copies after those of the
/// member it rebuilds.
struct Source {
    std::string archive_name;
    std::string archive;
    std::string path;
    u64 size{};
    u32 crc{};
};

struct Member {
    std::string archive_name; // As the pack writes it.
    std::string archive;      // Lower case.
    std::string path;         // Lower case, without a leading slash.
    u64 orig_size{};
    u32 orig_crc{};
    u64 new_size{};
    u32 new_crc{};
    std::filesystem::path delta;
    std::vector<Source> sources;
};

/// Bytes a pack replaces in the game's executable, which its members depend on.
struct CodePatch {
    u64 address{};
    std::vector<u8> orig;
    std::vector<u8> patched;
};

enum class CodeState {
    None,    // The pack has no code patches.
    Pending, // Not applied yet: the executable is not loaded.
    Applied,
    Failed, // The executable is not the version the pack was made for.
};

struct Pack {
    std::string name; // The layout or the mod.
    std::filesystem::path dir;
    bool motion_controls{true};
    bool has_input_override{};
    // The keyboard pack: its members are blank and slots.json says where the bound keys go.
    bool has_slots{};
    std::vector<Member> members;
    std::vector<CodePatch> code;
    CodeState code_state{CodeState::None};
};

u32 ReadLe32(const u8* bytes);
u32 Crc32(std::span<const u8> bytes);

/// A member's path as Member holds it.
std::string NormalizeMemberPath(std::string_view path);

/// The bytes of a file on the host, or nothing when it cannot be read.
std::optional<std::vector<u8>> ReadHostFile(const std::filesystem::path& path);

/// Loads prompt_mods/<game>/<folder>/pack.json. kind names the field that holds the folder name:
/// "layout" for a button prompt pack, "mod" for a mod pack.
std::optional<Pack> LoadPack(const std::string& game, const std::string& folder, const char* kind);

/// Builds a member from a GPD1 delta: COPY ops take ranges of the original, DATA ops carry the
/// bytes that are not in it.
std::optional<std::vector<u8>> ApplyDelta(std::span<const u8> orig, std::span<const u8> delta);

} // namespace PromptPacks
