// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>
#include <optional>
#include <ranges>
#include <string>

#include "core/prompt_packs/menu_text.h"

namespace PromptPacks::MenuText {

namespace {

// A text file: "txbL", a version, the file's size, the count of texts and the file's name; the
// texts' ids as FNV-1a hashes in rising order; each text's offset from the first one; the texts.
constexpr u64 HeaderSize = 40;
constexpr u64 SizeAt = 8;
constexpr u64 CountAt = 12;
// A text: its count of characters and of UTF-8 bytes, its count of runs and 22 bytes of how it is
// laid out; the bytes and one to four zeros, to a multiple of four; then each run of one font, from
// its first character to the one past its last.
constexpr u64 TextHead = 28;
constexpr u64 RunSize = 8;

u16 Read16(const std::vector<u8>& bytes, u64 at) {
    u16 value;
    std::memcpy(&value, bytes.data() + at, sizeof(value));
    return value;
}

u32 Read32(const std::vector<u8>& bytes, u64 at) {
    u32 value;
    std::memcpy(&value, bytes.data() + at, sizeof(value));
    return value;
}

void Write16(std::vector<u8>& bytes, u64 at, u16 value) {
    std::memcpy(bytes.data() + at, &value, sizeof(value));
}

void Append32(std::vector<u8>& bytes, u32 value) {
    const auto* const raw = reinterpret_cast<const u8*>(&value);
    bytes.insert(bytes.end(), raw, raw + sizeof(value));
}

u32 Hash(std::string_view id) {
    u32 hash = 0x811c9dc5;
    for (const char c : id) {
        hash = (hash ^ static_cast<u8>(c)) * 0x01000193;
    }
    return hash;
}

// The count of characters of UTF-8 words: a byte that does not continue a character starts one.
u16 Characters(std::string_view words) {
    return static_cast<u16>(
        std::ranges::count_if(words, [](char c) { return (static_cast<u8>(c) & 0xc0) != 0x80; }));
}

// The texts of a UI text file: their ids' hashes in rising order and each text's bytes.
struct Texts {
    std::vector<u32> hashes;
    std::vector<std::vector<u8>> records;
};

std::optional<Texts> ReadTexts(const std::vector<u8>& txb) {
    if (txb.size() < HeaderSize || std::memcmp(txb.data(), "txbL", 4) != 0 ||
        Read32(txb, SizeAt) != txb.size()) {
        return std::nullopt;
    }
    const u64 count = Read32(txb, CountAt);
    const u64 first = HeaderSize + 8 * count;
    if (first > txb.size()) {
        return std::nullopt;
    }
    Texts texts{std::vector<u32>(count), std::vector<std::vector<u8>>(count)};
    for (u64 i = 0; i < count; ++i) {
        texts.hashes[i] = Read32(txb, HeaderSize + 4 * i);
        const u64 begin = first + Read32(txb, HeaderSize + 4 * (count + i));
        const u64 end =
            i + 1 < count ? first + Read32(txb, HeaderSize + 4 * (count + i + 1)) : txb.size();
        if (begin > end || end > txb.size()) {
            return std::nullopt;
        }
        texts.records[i].assign(txb.begin() + begin, txb.begin() + end);
    }
    return texts;
}

// The UI text file txb with texts in place of its own.
std::vector<u8> WriteTexts(const std::vector<u8>& txb, const Texts& texts) {
    std::vector<u8> out(txb.begin(), txb.begin() + HeaderSize);
    for (const u32 hash : texts.hashes) {
        Append32(out, hash);
    }
    u32 offset = 0;
    for (const std::vector<u8>& record : texts.records) {
        Append32(out, offset);
        offset += static_cast<u32>(record.size());
    }
    for (const std::vector<u8>& record : texts.records) {
        out.insert(out.end(), record.begin(), record.end());
    }
    const u32 size = static_cast<u32>(out.size());
    const u32 count = static_cast<u32>(texts.hashes.size());
    std::memcpy(out.data() + SizeAt, &size, sizeof(size));
    std::memcpy(out.data() + CountAt, &count, sizeof(count));
    return out;
}

// A run of one font, from its first character to the one past its last.
struct Run {
    u16 begin;
    u16 end;
    u32 font;
};

struct Text {
    std::vector<u8> head;
    std::string words;
    std::vector<Run> runs;
};

std::optional<Text> ReadText(const std::vector<u8>& record) {
    if (record.size() < TextHead) {
        return std::nullopt;
    }
    const u64 size = Read16(record, 2);
    const u64 runs = TextHead + (size + 4) / 4 * 4;
    if (record.size() != runs + RunSize * Read16(record, 4)) {
        return std::nullopt;
    }
    Text text{{record.begin(), record.begin() + TextHead},
              {record.begin() + TextHead, record.begin() + TextHead + size},
              {}};
    for (u64 at = runs; at < record.size(); at += RunSize) {
        text.runs.push_back({Read16(record, at), Read16(record, at + 2), Read32(record, at + 4)});
    }
    return text;
}

std::vector<u8> WriteText(const Text& text) {
    std::vector<u8> record = text.head;
    Write16(record, 0, Characters(text.words));
    Write16(record, 2, static_cast<u16>(text.words.size()));
    Write16(record, 4, static_cast<u16>(text.runs.size()));
    record.insert(record.end(), text.words.begin(), text.words.end());
    record.resize(TextHead + (text.words.size() + 4) / 4 * 4);
    for (const Run& run : text.runs) {
        Append32(record, run.begin | u32{run.end} << 16);
        Append32(record, run.font);
    }
    return record;
}

// The byte of words where its character at starts.
u64 ByteOf(std::string_view words, u64 at) {
    u64 byte = 0;
    for (u64 seen = 0; byte < words.size(); ++byte) {
        if ((static_cast<u8>(words[byte]) & 0xc0) != 0x80 && seen++ == at) {
            break;
        }
    }
    return byte;
}

// The spaces between two prompts of a key guide, two or more or an ideographic one, before an icon
// that is not the first. Empty when there are none.
std::string_view Gap(const Text& text, u32 icon) {
    constexpr std::string_view Ideographic = "\xe3\x80\x80";
    const std::string_view words = text.words;
    for (const Run& run : text.runs) {
        if (run.font != icon || run.begin == 0) {
            continue;
        }
        const std::string_view before = words.substr(0, ByteOf(words, run.begin));
        std::string_view rest = before;
        u32 spaces = 0;
        bool wide = false;
        for (;;) {
            if (rest.ends_with(' ')) {
                rest.remove_suffix(1);
                ++spaces;
            } else if (rest.ends_with(Ideographic)) {
                rest.remove_suffix(Ideographic.size());
                wide = true;
            } else {
                break;
            }
        }
        if (spaces >= 2 || wide) {
            return before.substr(rest.size());
        }
    }
    return {};
}

// text with its last prompt, if that is the options button's, replaced by the Return to Game one.
Text WithReturn(Text text, const Text& to_game, u32 icon) {
    const auto last = std::ranges::find(text.runs | std::views::reverse, icon, &Run::font).base();
    if (last == text.runs.begin()) {
        return text;
    }
    const u16 at = std::prev(last)->begin;
    const u64 byte = ByteOf(text.words, at);
    if (byte >= text.words.size() || text.words[byte] != 'r') {
        return text;
    }
    text.words.resize(byte);
    text.runs.erase(std::prev(last), text.runs.end());
    for (Run run : to_game.runs) {
        run.begin += at;
        run.end += at;
        text.runs.push_back(run);
    }
    text.words.append(to_game.words);
    return text;
}

// The touch pad's letter, and the font of the icons' runs in its low byte.
constexpr char TouchPadIcon = 'k';
constexpr u8 IconFont = 0x1e;

// The texts about the touch pad's functions by their ids' hashes, and the letters that replace the
// touch pad's in each, in order.
struct TouchPadText {
    u32 hash;
    std::string_view letters;
};
constexpr std::array<TouchPadText, 28> TouchPadTexts{{
    // Type B to Type E: flick to evade.
    {0x4980ba61, "u"},
    {0xffd5f66a, "u"},
    {0xf6277da8, "u"},
    {0xd62b8cbd, "u"},
    {0x4880b8ce, "u"},
    {0x0713ae20, "u"},
    {0x80e24e89, "u"},
    {0xa9bdebe6, "u"},
    {0x7459ee2b, "u"},
    // Type A: tap for Normal Style, flick up for Lunar Style and down for Jupiter Style.
    {0x556add73, "u"},
    {0xbe8a6cec, "u"},
    {0xc0e4cc71, "u"},
    {0xbf8a6e7f, "uw"},
    {0x8b670f64, "wu"},
    {0xd52d6d07, "wu"},
    {0x74dfa8f5, "w"},
    {0x66bf3f40, "w"},
    {0xf6d3a9a8, "w"},
    {0x108af82a, "w"},
    {0xf90babe4, "w"},
    {0x2d84b200, "x"},
    {0xb68a06d9, "x"},
    {0xb98a0b92, "x"},
    {0x37960adf, "x"},
    {0x8e96f777, "x"},
    {0xe0c567f0, "x"},
    // Every type: flick up, or up and down, and flick down to move a cube.
    {0xc58cb688, "w"},
    {0xcb8cbffa, "x"},
}};

// The key guides (the prompts at the bottom of a menu) of the menus that the cancel button leaves
// without a prompt that says so.
constexpr std::array<std::string_view, 27> BackIds{
    "ui_keyguide_mission_01",     "ui_keyguide_mission_02",     "ui_keyguide_mission_05",
    "ui_keyguide_mission_06",     "ui_keyguide_mission_07",     "ui_keyguide_menu_01",
    "ui_keyguide_system_01",      "ui_keyguide_system_03",      "ui_keyguide_system_menu_02",
    "ui_keyguide_system_00",      "ui_keyguide_talisman_eq_01", "ui_keyguide_talisman_eq_02",
    "ui_keyguide_talisman_eq_03", "ui_keyguide_talisman_eq_04", "ui_keyguide_powerup_02",
    "ui_keyguide_map_01",         "ui_keyguide_map_02",         "ui_keyguide_mission_03",
    "ui_keyguide_costume_01",     "ui_keyguide_dokan_menu_01",  "ui_keyguide_kagu_01",
    "ui_keyguide_ranking_01",     "ui_keyguide_ranking_02",     "ui_keyguide_chosen_01",
    "ui_keyguide_info_spec_01",   "ui_keyguide_info_spec_03",   "ui_keyguide_info_spec_04",
};

// The key guides of BackIds whose last prompt, the options button's, says Back but returns to the
// game: it takes the words of the language's Return to Game (ui_keyguide_system_01).
constexpr std::array<std::string_view, 5> ReturnIds{
    "ui_keyguide_mission_01", "ui_keyguide_mission_02", "ui_keyguide_mission_05",
    "ui_keyguide_mission_06", "ui_keyguide_mission_07",
};

// The languages whose map key guide (ui_keyguide_map_01) nearly fills the line, 1612 units at
// most: Back does not fit in front of it.
constexpr std::array<std::string_view, 10> FullMapLanguages{"bp", "ca", "es", "fr", "it",
                                                            "mx", "nl", "pl", "pt", "ru"};

} // namespace

bool AddKeyboardTitle(std::vector<u8>& txb, std::string_view title) {
    auto texts = ReadTexts(txb);
    if (!texts) {
        return false;
    }
    std::vector<u32>& hashes = texts->hashes;
    std::vector<std::vector<u8>>& records = texts->records;
    const u16 characters = Characters(title);
    for (const Id& id : Ids) {
        const auto own = std::ranges::lower_bound(hashes, Hash(id.id));
        if (own == hashes.end() || *own != Hash(id.id)) {
            return false;
        }
        // The game's text, which is one run from its first character.
        const std::vector<u8>& text = records[own - hashes.begin()];
        if (text.size() < TextHead || Read16(text, 4) != 1) {
            return false;
        }
        const u64 run = TextHead + (Read16(text, 2) + 4) / 4 * 4;
        if (text.size() != run + RunSize || Read16(text, run) != 0) {
            return false;
        }
        std::vector<u8> added(text.begin(), text.begin() + TextHead);
        Write16(added, 0, characters);
        Write16(added, 2, static_cast<u16>(title.size()));
        added.insert(added.end(), title.begin(), title.end());
        added.resize(TextHead + (title.size() + 4) / 4 * 4);
        added.insert(added.end(), text.begin() + run, text.end());
        Write16(added, added.size() - RunSize + 2, characters);

        std::string keyboard{id.id};
        keyboard[id.at] = Keyboard;
        const u32 hash = Hash(keyboard);
        const auto place = std::ranges::lower_bound(hashes, hash);
        if (place != hashes.end() && *place == hash) {
            return false;
        }
        records.insert(records.begin() + (place - hashes.begin()), std::move(added));
        hashes.insert(place, hash);
    }

    txb = WriteTexts(txb, *texts);
    return true;
}

bool AddBackPrompts(std::vector<u8>& txb, std::string_view language) {
    auto texts = ReadTexts(txb);
    if (!texts) {
        return false;
    }
    const auto find = [&](std::string_view id) -> std::vector<u8>* {
        const auto own = std::ranges::lower_bound(texts->hashes, Hash(id));
        return own != texts->hashes.end() && *own == Hash(id)
                   ? &texts->records[own - texts->hashes.begin()]
                   : nullptr;
    };
    // The game's own Back prompt, whose icon it draws as the cancel button, and a key guide of
    // two prompts, whose spaces the key guides of one prompt take.
    const std::vector<u8>* const back_record = find("ui_keyguide_system_02");
    const std::vector<u8>* const pair_record = find("ui_keyguide_system_03");
    const std::vector<u8>* const to_game_record = find("ui_keyguide_system_01");
    auto back = back_record ? ReadText(*back_record) : std::nullopt;
    const auto pair = pair_record ? ReadText(*pair_record) : std::nullopt;
    const auto to_game = to_game_record ? ReadText(*to_game_record) : std::nullopt;
    if (!back || !pair || !to_game || back->runs.empty()) {
        return false;
    }
    const u32 icon = back->runs.front().font;
    // The Portuguese one ends in a space.
    while (back->words.ends_with(' ')) {
        back->words.pop_back();
    }
    const std::string_view pair_gap = Gap(*pair, icon);
    const bool full_map = std::ranges::find(FullMapLanguages, language) != FullMapLanguages.end();
    for (const std::string_view id : BackIds) {
        if (full_map && id == "ui_keyguide_map_01") {
            continue;
        }
        std::vector<u8>* const record = find(id);
        auto text = record ? ReadText(*record) : std::nullopt;
        if (!text || text->runs.empty()) {
            continue;
        }
        if (std::ranges::find(ReturnIds, id) != ReturnIds.end()) {
            text = WithReturn(std::move(*text), *to_game, icon);
        }
        const std::string_view own_gap = Gap(*text, icon);
        const std::string_view gap = own_gap.empty() ? pair_gap : own_gap;
        Text joined{text->head, back->words, back->runs};
        joined.words.append(gap);
        const auto shift = Characters(joined.words);
        // The gap is the Back prompt's, as the game's own key guides have it.
        joined.runs.back().end = shift;
        for (Run run : text->runs) {
            run.begin += shift;
            run.end += shift;
            joined.runs.push_back(run);
        }
        joined.words.append(text->words);
        *record = WriteText(joined);
    }
    txb = WriteTexts(txb, *texts);
    return true;
}

bool SetTouchPadIcons(std::vector<u8>& txb) {
    auto texts = ReadTexts(txb);
    if (!texts) {
        return false;
    }
    bool changed = false;
    for (const TouchPadText& wanted : TouchPadTexts) {
        const auto own = std::ranges::lower_bound(texts->hashes, wanted.hash);
        if (own == texts->hashes.end() || *own != wanted.hash) {
            continue;
        }
        std::vector<u8>& record = texts->records[own - texts->hashes.begin()];
        auto text = ReadText(record);
        if (!text) {
            continue;
        }
        std::vector<u64> icons;
        for (const Run& run : text->runs) {
            for (u64 at = run.begin; static_cast<u8>(run.font) == IconFont && at < run.end; ++at) {
                const u64 byte = ByteOf(text->words, at);
                if (byte < text->words.size() && text->words[byte] == TouchPadIcon) {
                    icons.push_back(byte);
                }
            }
        }
        // A language that words the text with other buttons keeps it.
        if (icons.size() != wanted.letters.size()) {
            continue;
        }
        for (u64 i = 0; i < icons.size(); ++i) {
            text->words[icons[i]] = wanted.letters[i];
        }
        record = WriteText(*text);
        changed = true;
    }
    if (changed) {
        txb = WriteTexts(txb, *texts);
    }
    return changed;
}

} // namespace PromptPacks::MenuText
