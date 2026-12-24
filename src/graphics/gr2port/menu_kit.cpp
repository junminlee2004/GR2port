// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "core/language/language.h"

#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/menu_kit.h"

namespace Gr2Port::MenuKit {

namespace {

// The code of the language the game shows, such as "EN" or "BP".
constexpr VAddr LanguageCode = 0x1cdf800;
// void FUN_014e0ea0(float volume, u32 sound, 0)
constexpr VAddr PlaySound = 0x14e0ea0;
// void FUN_011e09b0(key, int kind, int choice)
constexpr VAddr OpenDialogFunction = 0x11e09b0;
// The open dialog and its answer.
constexpr VAddr Dialog = 0x1eed678;
constexpr u64 DialogAnswer = 0x10;
// char* FUN_0150bf70(style, key, buffer, size): fills a style from the key's record and returns
// the record's text, or the buffer when the key has no record.
constexpr VAddr FillStyleFunction = 0x150bf70;
// void FUN_0150ce90(float* width, float* height, style, text): measures a text as it draws.
constexpr VAddr MeasureTextFunction = 0x150ce90;
// void FUN_0150c110(0, 0, matrix, style, text): queues a text, in pixels of the 1920x1080 canvas.
constexpr VAddr DrawTextFunction = 0x150c110;

// void FUN_01716410(vector, count): reserves a vector of u32.
constexpr VAddr Reserve = 0x1716410;
// void FUN_01306fd0(row): finishes a button row once its clip loaded.
constexpr VAddr RowLoaded = 0x1306fd0;
// The game's names: the button row's clip, its text slots and its button prompts.
constexpr VAddr RowAsset = 0x18f3e7d;
constexpr VAddr Text01 = 0x18f7194;
constexpr VAddr Text02 = 0x18f719b;
constexpr VAddr Text03 = 0x18f3e76;
constexpr VAddr CircleSlot = 0x18f72d1;
constexpr VAddr CrossSlot = 0x18f72df;
// A button row: its class, its kind and whether it has a caption.
constexpr VAddr RowClass = 0x1ae7d40;
constexpr u64 RowKind = 0x08;
constexpr u64 RowCaptioned = 0x3f;
constexpr s32 RowButton = 1;
constexpr s32 RowLoading = 1;
constexpr u64 RowNodes = 6;
constexpr float TextWidth = 370.0f;
constexpr float CaptionWidth = 580.0f;
// A clip's text bindings.
constexpr u64 ClipBindings = 0x08;
// A load request: its references, its callback and the callback's argument.
constexpr u64 RequestBytes = 0x18;
constexpr u64 RequestCallback = 0x08;
constexpr u64 RequestArgument = 0x10;

// A clip's resource: the count of its nodes and their descriptors, each with its name's hash; and
// the count of node states.
constexpr u64 ResourceNodeCount = 0xc8;
constexpr u64 ResourceNodes = 0xf0;
constexpr u64 NodeHash = 0x14;
constexpr u64 ResourceStateCount = 0xe0;
// A node's animation state: its clip's animations, the animation that plays and its speed.
constexpr u64 NodeStateBytes = 0x48;
constexpr u64 StateAnimations = 0x08;
constexpr u64 AnimationCount = 0x1c;
constexpr u64 StateSpeed = 0x10;
constexpr u64 StateAnimation = 0x2c;

using HandleFunction = void PS4_SYSV_ABI (*)(u64 handle);
using BindFunction = void PS4_SYSV_ABI (*)(u64 bindings, const char* slot, const char* key);
using WidthFunction = void PS4_SYSV_ABI (*)(float width, u64 bindings, const char* key);
using LoadFunction = void PS4_SYSV_ABI (*)(u64 request, u64 clip, const char* asset,
                                           const char* name);
using ReserveFunction = void PS4_SYSV_ABI (*)(u64 vector, u64 count);
using AlignFunction = s32 PS4_SYSV_ABI (*)(u64 heap, u64* block, u64 alignment, u64 size);
using FreeFunction = void PS4_SYSV_ABI (*)(u64 heap, u64 block);
using SoundFunction = void PS4_SYSV_ABI (*)(float volume, u32 sound, u64 unused);
using DialogFunction = void PS4_SYSV_ABI (*)(const char* key, s32 kind, s32 choice);
using PlayFunction = void PS4_SYSV_ABI (*)(float speed, float start, u64 clip, u32 node,
                                           u32 animation);
using FillStyleType = const char* PS4_SYSV_ABI (*)(TextStyle* style, const char* key, char* buffer,
                                                   s32 size);
using MeasureTextType = void PS4_SYSV_ABI (*)(float* width, float* height, TextStyle* style,
                                              const char* text);
using DrawTextType = void PS4_SYSV_ABI (*)(const float* width, const float* height,
                                           const float* matrix, TextStyle* style, const char* text);

// A text record of the game's bank: a 0x1c byte header (the counts of characters, bytes and
// attributes, then the style), the UTF-8 text with its terminator, padded to 4 bytes, then the
// attributes, 8 bytes each: a first and an end character and four bytes of style.
constexpr size_t RecordAttribute = 8;

// The console language of each language the game has text in, but its two Englishes.
struct GameLanguage {
    const char* code;
    int console_language;
};
constexpr std::array GameLanguages{
    GameLanguage{"JP", 0},  GameLanguage{"FR", 2},  GameLanguage{"ES", 3},  GameLanguage{"DE", 4},
    GameLanguage{"IT", 5},  GameLanguage{"NL", 6},  GameLanguage{"PT", 7},  GameLanguage{"RU", 8},
    GameLanguage{"KR", 9},  GameLanguage{"CT", 10}, GameLanguage{"CS", 11}, GameLanguage{"PL", 16},
    GameLanguage{"BP", 17}, GameLanguage{"MX", 20}, GameLanguage{"CA", 22},
};

VAddr g_base = 0;

} // namespace

void SetBase(VAddr module_base) {
    g_base = module_base;
}

VAddr Game(VAddr address) {
    return g_base + address - Hooks::CodeBase;
}

bool MakeButtonRow(VAddr row, const std::array<std::string, 3>& keys, float length) {
    const u64 heap = Load<u64>(Game(Heap));
    u64 request = 0;
    if (Call<AlignFunction>(HeapAlign)(heap, &request, 0x20, RequestBytes) != 0 || request == 0) {
        return false;
    }
    Store<s32>(request, 1);
    Store<u64>(request + RequestCallback, 0);
    Store<u64>(request + RequestArgument, 0);
    Store<u64>(row, Game(RowClass));
    Store<s32>(row + RowKind, RowButton);
    Call<HandleFunction>(MakeHandle)(row + RowHandle);
    Store<float>(row + RowLength, length);
    const u64 handle = Load<u64>(row + RowHandle);
    const u64 clip = handle != 0 ? Load<u64>(handle + HandleClip) : 0;
    if (clip == 0) {
        Call<FreeFunction>(HeapFree)(heap, request);
        return false;
    }
    const auto bind = Call<BindFunction>(BindText);
    const auto width = Call<WidthFunction>(BindWidth);
    const u64 bindings = clip + ClipBindings;
    const float text_width = length * 100.0f + TextWidth;
    bind(bindings, reinterpret_cast<const char*>(Game(Text01)), keys[0].c_str());
    width(text_width, bindings, keys[0].c_str());
    bind(bindings, reinterpret_cast<const char*>(Game(Text02)), keys[1].c_str());
    width(text_width, bindings, keys[1].c_str());
    if (!keys[2].empty()) {
        bind(bindings, reinterpret_cast<const char*>(Game(Text03)), keys[2].c_str());
        width(CaptionWidth, bindings, keys[2].c_str());
        Store<u8>(row + RowCaptioned, 1);
    }
    if (Load<u32>(Game(DecideButton)) != 1) {
        bind(bindings, reinterpret_cast<const char*>(Game(CircleSlot)),
             reinterpret_cast<const char*>(Game(CrossSlot)));
    }
    const char* const asset = reinterpret_cast<const char*>(Game(RowAsset));
    Call<LoadFunction>(LoadClip)(request, clip, asset, asset);
    Call<ReserveFunction>(Reserve)(row + RowNodeList, RowNodes);
    Store<s32>(row + RowLoad, RowLoading);
    Store<u64>(request + RequestCallback, Game(RowLoaded));
    Store<u64>(request + RequestArgument, row);
    // The last reference to the request runs its callback and frees it.
    if (std::atomic_ref<s32>{*reinterpret_cast<s32*>(request)}.fetch_sub(1) == 1) {
        Call<RowFunction>(RowLoaded)(row);
        Call<FreeFunction>(HeapFree)(heap, request);
    }
    return true;
}

std::vector<u8> MakeRecord(u64 model, std::string_view text) {
    const u16 characters = static_cast<u16>(
        std::ranges::count_if(text, [](char byte) { return (byte & 0xc0) != 0x80; }));
    const u16 bytes = static_cast<u16>(text.size());
    const s16 attributes = Load<s16>(model + 4) > 0 ? 1 : 0;
    const size_t attribute_offset = RecordHeader + ((text.size() + 4) & ~size_t{3});
    std::vector<u8> record(attribute_offset + attributes * RecordAttribute);
    std::memcpy(record.data(), reinterpret_cast<const void*>(model), RecordHeader);
    std::memcpy(record.data(), &characters, sizeof(characters));
    std::memcpy(record.data() + 2, &bytes, sizeof(bytes));
    std::memcpy(record.data() + 4, &attributes, sizeof(attributes));
    std::memcpy(record.data() + RecordHeader, text.data(), text.size());
    if (attributes != 0) {
        const u64 model_attribute = model + RecordHeader + ((Load<u16>(model + 2) + 4) & ~3);
        u8* const attribute = record.data() + attribute_offset;
        std::memcpy(attribute, reinterpret_cast<const void*>(model_attribute), RecordAttribute);
        const u16 first = 0;
        std::memcpy(attribute, &first, sizeof(first));
        std::memcpy(attribute + 2, &characters, sizeof(characters));
    }
    return record;
}

int ShownLanguage() {
    const char* const code = g_base != 0 ? Load<const char*>(Game(LanguageCode)) : nullptr;
    if (code != nullptr) {
        for (const GameLanguage& language : GameLanguages) {
            if (std::strcmp(code, language.code) == 0) {
                return language.console_language;
            }
        }
    }
    return -1;
}

std::string Shown(std::string_view english) {
    const int language = ShownLanguage();
    return language >= 0 ? Language::TextIn(language, english) : std::string(english);
}

bool CircleDecides() {
    // The game keeps 1 for Circle and 2 for Cross.
    return g_base != 0 && Load<u32>(Game(DecideButton)) == 1;
}

u32 ButtonBit(VAddr number) {
    const u32 bit = Load<u32>(Game(number));
    return bit < 0x1b ? 1u << bit : 0;
}

void Sound(u32 sound) {
    Call<SoundFunction>(PlaySound)(1.0f, sound, 0);
}

void OpenDialog(const char* key, s32 kind, s32 choice) {
    Call<DialogFunction>(OpenDialogFunction)(key, kind, choice);
}

s32 Answer() {
    return Load<s32>(Load<u64>(Game(Dialog)) + DialogAnswer);
}

void PlayTrack(u64 handle, size_t track_index, size_t animation) {
    Track* const first = Load<Track*>(handle + HandleFirstTrack);
    const Track* const last = Load<const Track*>(handle + HandleLastTrack);
    if (static_cast<size_t>(last - first) <= track_index) {
        return;
    }
    Track& track = first[track_index];
    if (static_cast<size_t>(track.last - track.first) <= animation) {
        return;
    }
    Call<PlayFunction>(Play)(1.0f / 30.0f, 0.0f, Load<u64>(handle + HandleClip), track.node,
                             track.first[animation]);
    track.reversed = 0;
    track.current = static_cast<u32>(animation);
}

bool Playing(u64 handle, size_t track_index, size_t animation) {
    const Track* const first = Load<const Track*>(handle + HandleFirstTrack);
    const Track* const last = Load<const Track*>(handle + HandleLastTrack);
    const u64 clip = Load<u64>(handle + HandleClip);
    if (static_cast<size_t>(last - first) <= track_index || clip == 0) {
        return false;
    }
    const Track& track = first[track_index];
    if (static_cast<size_t>(track.last - track.first) <= animation ||
        track.node >= Load<u32>(Load<u64>(clip + ClipResource) + ResourceStateCount)) {
        return false;
    }
    const u64 state = Load<u64>(clip + ClipNodeStates) + u64{track.node} * NodeStateBytes;
    const u32 id = track.first[animation];
    if (id >= Load<u32>(Load<u64>(state + StateAnimations) + AnimationCount) ||
        Load<u32>(state + StateAnimation) != id) {
        return false;
    }
    const float speed = Load<float>(state + StateSpeed);
    return track.reversed == 0 ? speed > 0.0f : speed < 0.0f;
}

u32 FindNode(u64 clip, u32 hash) {
    if (clip == 0) {
        return NoNode;
    }
    const u64 resource = Load<u64>(clip + ClipResource);
    const u32 count = Load<u32>(resource + ResourceNodeCount);
    const u64 nodes = Load<u64>(resource + ResourceNodes);
    for (u32 i = 0; i < count; ++i) {
        if (Load<u32>(Load<u64>(nodes + u64{i} * 8) + NodeHash) == hash) {
            return i;
        }
    }
    return NoNode;
}

const char* FillStyle(TextStyle& style, const char* key, std::span<char> buffer) {
    const char* const text = Call<FillStyleType>(FillStyleFunction)(
        &style, key, buffer.data(), static_cast<s32>(buffer.size()));
    return text == buffer.data() ? nullptr : text;
}

std::array<float, 2> MeasureText(TextStyle& style, const char* text) {
    float width = 0.0f;
    float height = 0.0f;
    Call<MeasureTextType>(MeasureTextFunction)(&width, &height, &style, text);
    return {width, height};
}

void QueueText(TextStyle& style, const char* text, float x, float y, float scale) {
    alignas(16) const std::array<float, 16> matrix{
        scale, 0.0f, 0.0f, 0.0f, 0.0f, scale, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, x, y, 0.0f, 0.0f};
    Call<DrawTextType>(DrawTextFunction)(nullptr, nullptr, matrix.data(), &style, text);
}

} // namespace Gr2Port::MenuKit
