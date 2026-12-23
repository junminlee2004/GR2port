// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <charconv>
#include <cstring>
#include <fstream>
#include <iterator>
#include <system_error>
#include <type_traits>
#include <utility>

#include <nlohmann/json.hpp>
#include <zlib.h>

#include "common/logging/log.h"
#include "common/path_util.h"
#include "common/string_util.h"
#include "core/prompt_packs/pack.h"

namespace PromptPacks {

namespace {

constexpr u64 MaxPackFormat = 3;
constexpr u64 MaxCodePatchSize = 4096;

template <typename T>
std::optional<T> Field(const nlohmann::json& object, const char* key) {
    const auto it = object.find(key);
    if (it == object.end()) {
        return std::nullopt;
    }
    if constexpr (std::is_same_v<T, std::string>) {
        if (!it->is_string()) {
            return std::nullopt;
        }
    } else if constexpr (std::is_same_v<T, bool>) {
        if (!it->is_boolean()) {
            return std::nullopt;
        }
    } else if (!it->is_number_unsigned()) {
        return std::nullopt;
    }
    return it->get<T>();
}

std::optional<u32> ParseCrc(const std::string& text) {
    u32 value{};
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value, 16);
    if (text.size() != 8 || result.ec != std::errc{} || result.ptr != end) {
        return std::nullopt;
    }
    return value;
}

bool IsSafeRelative(const std::filesystem::path& path) {
    return !path.is_absolute() &&
           std::none_of(path.begin(), path.end(),
                        [](const std::filesystem::path& part) { return part == ".."; });
}

std::optional<std::vector<u8>> ParseHex(const std::string& text) {
    if (text.empty() || text.size() % 2 != 0) {
        return std::nullopt;
    }
    std::vector<u8> bytes(text.size() / 2);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const char* first = text.data() + 2 * i;
        const auto result = std::from_chars(first, first + 2, bytes[i], 16);
        if (result.ec != std::errc{} || result.ptr != first + 2) {
            return std::nullopt;
        }
    }
    return bytes;
}

std::optional<CodePatch> ParseCodePatch(const nlohmann::json& object) {
    const auto address = Field<std::string>(object, "address");
    const auto orig = Field<std::string>(object, "orig");
    const auto patched = Field<std::string>(object, "new");
    if (!address || !orig || !patched || !address->starts_with("0x")) {
        return std::nullopt;
    }
    u64 value{};
    const char* end = address->data() + address->size();
    const auto result = std::from_chars(address->data() + 2, end, value, 16);
    auto orig_bytes = ParseHex(*orig);
    auto patched_bytes = ParseHex(*patched);
    if (result.ec != std::errc{} || result.ptr != end || value < CodeBase || !orig_bytes ||
        !patched_bytes || orig_bytes->size() != patched_bytes->size() ||
        orig_bytes->size() > MaxCodePatchSize) {
        return std::nullopt;
    }
    return CodePatch{
        .address = value,
        .orig = std::move(*orig_bytes),
        .patched = std::move(*patched_bytes),
    };
}

std::optional<Source> ParseSource(const nlohmann::json& object) {
    const auto archive = Field<std::string>(object, "archive");
    const auto path = Field<std::string>(object, "path");
    const auto size = Field<u64>(object, "size");
    const auto crc = Field<std::string>(object, "crc32");
    const auto crc_value = crc ? ParseCrc(*crc) : std::nullopt;
    if (!archive || !path || !size || !crc_value) {
        return std::nullopt;
    }
    return Source{
        .archive_name = *archive,
        .archive = Common::ToLower(*archive),
        .path = NormalizeMemberPath(*path),
        .size = *size,
        .crc = *crc_value,
    };
}

std::optional<Member> ParseMember(const nlohmann::json& object, const std::filesystem::path& dir) {
    const auto archive = Field<std::string>(object, "archive");
    const auto path = Field<std::string>(object, "path");
    const auto orig_size = Field<u64>(object, "orig_size");
    const auto orig_crc = Field<std::string>(object, "orig_crc32");
    const auto new_size = Field<u64>(object, "new_size");
    const auto new_crc = Field<std::string>(object, "new_crc32");
    const auto delta = Field<std::string>(object, "delta");
    if (!archive || !path || !orig_size || !orig_crc || !new_size || !new_crc || !delta) {
        return std::nullopt;
    }
    const auto orig_crc_value = ParseCrc(*orig_crc);
    const auto new_crc_value = ParseCrc(*new_crc);
    const std::filesystem::path delta_path{*delta};
    if (!orig_crc_value || !new_crc_value || !IsSafeRelative(delta_path)) {
        return std::nullopt;
    }
    Member member{
        .archive_name = *archive,
        .archive = Common::ToLower(*archive),
        .path = NormalizeMemberPath(*path),
        .orig_size = *orig_size,
        .orig_crc = *orig_crc_value,
        .new_size = *new_size,
        .new_crc = *new_crc_value,
        .delta = dir / delta_path,
    };
    if (const auto sources = object.find("sources"); sources != object.end()) {
        if (!sources->is_array()) {
            return std::nullopt;
        }
        for (const auto& item : *sources) {
            auto source = ParseSource(item);
            if (!source) {
                return std::nullopt;
            }
            member.sources.push_back(std::move(*source));
        }
    }
    return member;
}

} // namespace

u32 ReadLe32(const u8* bytes) {
    return static_cast<u32>(bytes[0]) | static_cast<u32>(bytes[1]) << 8 |
           static_cast<u32>(bytes[2]) << 16 | static_cast<u32>(bytes[3]) << 24;
}

u32 Crc32(std::span<const u8> bytes) {
    return static_cast<u32>(crc32_z(crc32_z(0, nullptr, 0), bytes.data(), bytes.size()));
}

std::string NormalizeMemberPath(std::string_view path) {
    while (path.starts_with('/')) {
        path.remove_prefix(1);
    }
    return Common::ToLower(path);
}

std::optional<std::vector<u8>> ReadHostFile(const std::filesystem::path& path) {
    std::ifstream file{path, std::ios::binary};
    if (!file) {
        return std::nullopt;
    }
    std::vector<u8> bytes{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    if (file.bad()) {
        return std::nullopt;
    }
    return bytes;
}

std::optional<Pack> LoadPack(const std::string& game, const std::string& folder, const char* kind) {
    Pack pack{
        .name = folder,
        .dir =
            Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "prompt_mods" / game / folder,
    };
    const auto manifest_path = pack.dir / "pack.json";
    std::ifstream file{manifest_path};
    if (!file) {
        LOG_ERROR(Loader, "Prompt packs: {} is missing, the {} pack is not applied",
                  Common::FS::PathToUTF8String(manifest_path), folder);
        return std::nullopt;
    }
    const auto root = nlohmann::json::parse(file, nullptr, false);
    const auto members = root.is_object() ? root.find("members") : root.end();
    const auto format = root.is_object() ? Field<u64>(root, "format") : std::nullopt;
    if (!format || *format == 0 || *format > MaxPackFormat ||
        Field<std::string>(root, "game") != game || Field<std::string>(root, kind) != folder ||
        members == root.end() || !members->is_array()) {
        LOG_ERROR(Loader, "Prompt packs: {} is not a {} pack for {} {}",
                  Common::FS::PathToUTF8String(manifest_path), kind, game, folder);
        return std::nullopt;
    }
    for (const auto& object : *members) {
        auto member = ParseMember(object, pack.dir);
        if (!member) {
            LOG_ERROR(Loader, "Prompt packs: {} holds a malformed member {}",
                      Common::FS::PathToUTF8String(manifest_path), object.dump());
            return std::nullopt;
        }
        pack.members.push_back(std::move(*member));
    }
    if (const auto code = root.find("code"); code != root.end()) {
        if (!code->is_array()) {
            LOG_ERROR(Loader, "Prompt packs: {} holds malformed code patches",
                      Common::FS::PathToUTF8String(manifest_path));
            return std::nullopt;
        }
        for (const auto& object : *code) {
            auto patch = ParseCodePatch(object);
            if (!patch) {
                LOG_ERROR(Loader, "Prompt packs: {} holds a malformed code patch {}",
                          Common::FS::PathToUTF8String(manifest_path), object.dump());
                return std::nullopt;
            }
            pack.code.push_back(std::move(*patch));
        }
        if (!pack.code.empty()) {
            pack.code_state = CodeState::Pending;
        }
    }
    pack.motion_controls = Field<bool>(root, "motion_controls").value_or(true);
    std::error_code ec;
    pack.has_input_override = std::filesystem::is_regular_file(pack.dir / "input.ini", ec);
    pack.has_slots = std::filesystem::is_regular_file(pack.dir / "slots.json", ec);
    LOG_INFO(Loader, "Prompt packs: {} {} {} with {} members", game, folder,
             Field<std::string>(root, "version").value_or("(no version)"), pack.members.size());
    return pack;
}

std::optional<std::vector<u8>> ApplyDelta(std::span<const u8> orig, std::span<const u8> delta) {
    u64 pos = 0;
    const auto take = [&](u64 count) -> const u8* {
        if (delta.size() - pos < count) {
            return nullptr;
        }
        const u8* bytes = delta.data() + pos;
        pos += count;
        return bytes;
    };
    const u8* header = take(16);
    if (header == nullptr || std::memcmp(header, "GPD1", 4) != 0 ||
        ReadLe32(header + 4) != orig.size()) {
        return std::nullopt;
    }
    const u64 new_size = ReadLe32(header + 8);
    const u32 op_count = ReadLe32(header + 12);
    std::vector<u8> member;
    member.reserve(new_size);
    for (u32 i = 0; i < op_count; ++i) {
        const u8* kind = take(1);
        if (kind == nullptr) {
            return std::nullopt;
        }
        if (*kind == 0) {
            const u8* args = take(8);
            if (args == nullptr) {
                return std::nullopt;
            }
            const u64 offset = ReadLe32(args);
            const u64 length = ReadLe32(args + 4);
            if (offset > orig.size() || length > orig.size() - offset ||
                length > new_size - member.size()) {
                return std::nullopt;
            }
            member.insert(member.end(), orig.data() + offset, orig.data() + offset + length);
        } else if (*kind == 1) {
            const u8* args = take(4);
            if (args == nullptr) {
                return std::nullopt;
            }
            const u64 length = ReadLe32(args);
            const u8* bytes = take(length);
            if (bytes == nullptr || length > new_size - member.size()) {
                return std::nullopt;
            }
            member.insert(member.end(), bytes, bytes + length);
        } else {
            return std::nullopt;
        }
    }
    if (member.size() != new_size || pos != delta.size()) {
        return std::nullopt;
    }
    return member;
}

} // namespace PromptPacks
