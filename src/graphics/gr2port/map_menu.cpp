// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <vector>

#include "common/logging/log.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/map_menu.h"
#include "graphics/gr2port/menu_kit.h"

namespace Gr2Port::MapMenu {

namespace {

using namespace MenuKit;

// void FUN_012b30a0(map) and FUN_012b2520(map): the map's frame, which reads the quick menu's
// input and runs its rows, and the map's end.
constexpr Hooks::Entry UpdateMap{0x12b30a0, 6, Hooks::FramePrologue};
constexpr Hooks::Entry EndMap{0x12b2520, 6, Hooks::FramePrologue};
// void FUN_012befe0(map): opens the quick menu: places its rows, sets their texts and slides them
// in.
constexpr Hooks::Entry OpenList{0x12befe0, 6, Hooks::FramePrologue};
// bool FUN_012b03a0(list, char up): moves the quick menu's selection to the next row that is on,
// and returns whether it moved.
constexpr Hooks::Entry MoveSelection{0x12b03a0, 6, {0x83, 0x7f, 0x34, 0x02, 0x75, 0x09}};

// void FUN_01394df0(u64* handle) makes a clip handle, and FUN_01394ed0(handle) ends one.
constexpr VAddr MakeHandle = 0x1394df0;
constexpr VAddr EndClip = 0x1394ed0;
// void FUN_013db4a0(bindings, slot, key): shows key in a clip's slot.
constexpr VAddr BindText = 0x13db4a0;
// void FUN_013e10f0(request, clip, asset, asset): starts a clip's load. The request holds a count
// of its loads, a callback and its argument.
constexpr VAddr LoadClip = 0x13e10f0;
// bool FUN_01395f60(handle, node, animation): adds an animation to the track of a node.
constexpr VAddr AddAnimation = 0x1395f60;
// entry FUN_013967a0(handle, u32 node, u32 index): the text a clip handle shows at a node, made
// when the node has fewer than index + 1 of them. FUN_01390fb0(text, key) sets its key.
constexpr VAddr AttachText = 0x13967a0;
constexpr VAddr SetTextKey = 0x1390fb0;
// void FUN_01395160(handle): a clip's frame. FUN_01395e30(clip, u32 node, offset) moves a node.
constexpr VAddr TickClip = 0x1395160;
constexpr VAddr MoveNode = 0x1395e30;
// bool FUN_013e0e20(float speed, float start, clip, u32 node, u32 animation)
constexpr VAddr Play = 0x13e0e20;

// The heap of the interface.
constexpr VAddr Heap = 0x1cdf970;
constexpr VAddr HeapAlign = 0x17f56f0;
constexpr VAddr HeapFree = 0x17f56b0;

// The map's quick menu: its rows, their offset, its state and whether a row moves, in which the
// menu takes no input.
constexpr u64 MapList = 0x90;
constexpr u64 ListRows = 0x08;
constexpr u64 ListOffset = 0x20;
constexpr u64 ListState = 0x34;
constexpr u64 ListBusy = 0x39;
constexpr s32 ListOpen = 2;

// A clip's slots, its load state, and the time of a node's animation.
constexpr u64 ClipBindings = 0x08;
constexpr u64 ClipLoad = 0x90;
constexpr s32 ClipReady = 4;
constexpr u64 NodeStateBytes = 0x48;
constexpr u64 StateTime = 0x40;

// The hashes of the node that slides a row and the node of its text.
constexpr u32 RootNode = 0x8818e8f2;
constexpr u32 TextNode = 0x2d0ce7eb;
// An attached text's box width, whether it is laid out and whether it is hidden.
constexpr u64 TextWidth = 0x14;
constexpr u64 TextLaidOut = 0x165;
constexpr u64 TextHidden = 0x164;
constexpr float RowTextWidth = 595.0f;

// A row's tracks: its slide and, with its frame held, its length.
constexpr size_t SlideTrack = 0;
constexpr size_t LengthTrack = 1;
constexpr std::array SlideNames{"in", "idle", "slin", "slidle", "slout", "out"};
enum Slide : u32 { SlideIn, Idle, SelectIn, Selected, SelectOut, SlideOut };

constexpr char Asset[] = "map_quick_list";
// The keys of the row's text and of its text while selected, and the game's texts whose records
// give their styles.
constexpr std::array Keys{"gr2port_map_back_1", "gr2port_map_back_2"};
constexpr std::array Models{"ui_map_qlist_01", "ui_map_qlist_02"};
// The game's own Back, in each language it has.
constexpr char BackKey[] = "ui_challenge_selects_03";

// A row of the quick menu.
struct Row {
    u64 handle;
    u32 root;
    u8 selected;
    u8 enabled;
};
static_assert(sizeof(Row) == 0x10);
constexpr size_t GameRows = 5;

struct Request {
    s32 loads;
    u64 callback;
    u64 argument;
};
static_assert(sizeof(Request) == 0x18);

using MapFunction = u64 PS4_SYSV_ABI (*)(u64 map);
using MoveSelectionFunction = bool PS4_SYSV_ABI (*)(u64 list, char up);
using MakeHandleFunction = void PS4_SYSV_ABI (*)(u64* handle);
using HandleFunction = void PS4_SYSV_ABI (*)(u64 handle);
using BindFunction = void PS4_SYSV_ABI (*)(u64 bindings, const char* slot, const char* key);
using LoadFunction = void PS4_SYSV_ABI (*)(Request* request, u64 clip, const char* asset,
                                           const char* name);
using AddAnimationFunction = bool PS4_SYSV_ABI (*)(u64 handle, const char* node,
                                                   const char* animation);
using AttachTextFunction = u64 PS4_SYSV_ABI (*)(u64 handle, u32 node, u32 index);
using SetTextKeyFunction = void PS4_SYSV_ABI (*)(u64 text, const char* key);
using MoveNodeFunction = void PS4_SYSV_ABI (*)(u64 clip, u32 node, u64 offset);
using PlayFunction = bool PS4_SYSV_ABI (*)(float speed, float start, u64 clip, u32 node,
                                           u32 animation);
using AlignFunction = s32 PS4_SYSV_ABI (*)(u64 heap, Request** block, u64 alignment, u64 size);
using FreeFunction = void PS4_SYSV_ABI (*)(u64 heap, u64 block);

MapFunction g_update_map = nullptr;
MapFunction g_end_map = nullptr;
MapFunction g_open_list = nullptr;

// The added row. It is enabled while the quick menu shows it.
Row g_row{};
// The handle of the quick menu's first row.
u64 g_first = 0;
// The places of the game's last two rows, and the place one step below them, which the list's last
// row takes.
const Node* g_above = nullptr;
const Node* g_last = nullptr;
Node g_below{};

std::mutex g_records_mutex;
std::array<std::vector<u8>, Keys.size()> g_records;

u64 ClipOf(const Row& row) {
    return Load<u64>(row.handle + HandleClip);
}

const Track* TrackOf(const Row& row, size_t index) {
    return Load<const Track*>(row.handle + HandleFirstTrack) + index;
}

// The quick menu's rows in the order it shows them.
std::array<Row*, GameRows + 1> Order(u64 list) {
    Row* const rows = Load<Row*>(list + ListRows);
    return {&rows[0], &g_row, &rows[1], &rows[2], &rows[3], &rows[4]};
}

// Makes the row's clip and starts its load, as the map makes its own rows'.
void Make() {
    const u64 heap = Load<u64>(Game(Heap));
    Request* request = nullptr;
    if (Call<AlignFunction>(HeapAlign)(heap, &request, 0x20, sizeof(Request)) != 0) {
        return;
    }
    *request = {.loads = 1, .callback = 0, .argument = 0};
    Call<MakeHandleFunction>(MakeHandle)(&g_row.handle);
    const u64 clip = ClipOf(g_row);
    if (!CircleDecides()) {
        Call<BindFunction>(BindText)(clip + ClipBindings, "button_circle", "button_cross");
    }
    Call<LoadFunction>(LoadClip)(request, clip, Asset, Asset);
    // The last load to end frees the request.
    if (std::atomic_ref<s32>{request->loads}.fetch_sub(1) == 1) {
        Call<FreeFunction>(HeapFree)(heap, reinterpret_cast<u64>(request));
    }
}

// Calls use(text, index) for the row's plain text and its text while selected.
template <typename Use>
void ForTexts(Use use) {
    const u32 node = FindNode(ClipOf(g_row), TextNode);
    for (u32 i = 0; i < Keys.size(); ++i) {
        if (const u64 entry = Call<AttachTextFunction>(AttachText)(g_row.handle, node, i);
            entry != 0) {
            use(Load<AttachedText>(entry).text, i);
        }
    }
}

// Sets up the loaded clip's tracks and texts.
void SetUp() {
    for (const char* const name : SlideNames) {
        Call<AddAnimationFunction>(AddAnimation)(g_row.handle, "loc_root", name);
    }
    Call<AddAnimationFunction>(AddAnimation)(g_row.handle, "loc_scale", "scale");
    g_row.root = FindNode(ClipOf(g_row), RootNode);
    ForTexts([](u64 text, u32 i) {
        Call<SetTextKeyFunction>(SetTextKey)(text, Keys[i]);
        Store<float>(text + TextWidth, RowTextWidth);
        Store<u8>(text + TextLaidOut, 0);
    });
}

void ShowText(bool selected) {
    ForTexts([selected](u64 text, u32 i) { Store<u8>(text + TextHidden, (i == 1) != selected); });
}

void PlaceLast() {
    g_below.world = g_last->world;
    g_below.opacity = g_last->opacity;
    for (size_t i = 12; i < 15; ++i) {
        g_below.world[i] += g_last->world[i] - g_above->world[i];
    }
}

// Hangs the row from the place of the game's second row and each row after it one place further
// down, then slides the row in.
void Show(u64 list) {
    const std::array<Row*, GameRows + 1> order = Order(list);
    // The place of each of the game's rows, then the added place.
    std::array<const Node*, GameRows + 1> places{};
    places[0] = Load<const Node*>(ClipOf(*order[0]) + ClipParent);
    for (size_t i = 1; i < GameRows; ++i) {
        places[i] = Load<const Node*>(ClipOf(*order[i + 1]) + ClipParent);
    }
    places[GameRows] = &g_below;
    g_above = places[GameRows - 2];
    g_last = places[GameRows - 1];
    PlaceLast();
    for (size_t i = 1; i < order.size(); ++i) {
        Store<const Node*>(ClipOf(*order[i]) + ClipParent, places[i]);
    }
    g_first = order[0]->handle;
    g_row.selected = 0;
    g_row.enabled = 1;
    ShowText(false);
    PlayTrack(g_row.handle, SlideTrack, SlideIn);
    // The length the quick menu gave its own rows.
    const u64 states = Load<u64>(ClipOf(*order[0]) + ClipNodeStates);
    const Track& length = *TrackOf(*order[0], LengthTrack);
    const double time = Load<double>(states + u64{length.node} * NodeStateBytes + StateTime);
    const Track& own = *TrackOf(g_row, LengthTrack);
    Call<PlayFunction>(Play)(0.0f, static_cast<float>(time), ClipOf(g_row), own.node, own.first[0]);
}

// The row's frame, in the steps the map runs its own rows through.
void Tick(u64 list) {
    const u32 slide = TrackOf(g_row, SlideTrack)->current;
    const bool playing = Playing(g_row.handle, SlideTrack, slide);
    const bool selected = g_row.selected != 0;
    const bool looks_selected = slide == SelectIn || slide == Selected;
    bool busy = playing && slide != Idle && slide != Selected;
    if (slide != SlideOut && TrackOf(*Order(list)[0], SlideTrack)->current == SlideOut) {
        PlayTrack(g_row.handle, SlideTrack, SlideOut);
        ShowText(false);
        g_row.selected = 0;
        busy = true;
    } else if (slide != SlideOut && selected != looks_selected && (slide != SlideIn || !playing)) {
        PlayTrack(g_row.handle, SlideTrack, selected ? SelectIn : SelectOut);
        ShowText(selected);
        busy = true;
    } else if (!playing && slide == SelectIn) {
        PlayTrack(g_row.handle, SlideTrack, Selected);
    } else if (!playing && (slide == SlideIn || slide == SelectOut)) {
        PlayTrack(g_row.handle, SlideTrack, Idle);
    }
    if (busy) {
        Store<u8>(list + ListBusy, 1);
    }
    Call<HandleFunction>(TickClip)(g_row.handle);
    Call<MoveNodeFunction>(MoveNode)(ClipOf(g_row), g_row.root, list + ListOffset);
}

u64 PS4_SYSV_ABI OnOpenList(u64 map) {
    const u64 result = Core::Recompiled::Call(g_open_list, map);
    g_row.enabled = 0;
    const u64 list = Load<u64>(map + MapList);
    if (g_row.handle == 0 || Load<s32>(list + ListState) != ListOpen ||
        Load<s32>(ClipOf(g_row) + ClipLoad) < ClipReady) {
        return result;
    }
    // The clip has no tracks until its first set-up.
    if (TrackOf(g_row, 0) == Load<const Track*>(g_row.handle + HandleLastTrack)) {
        SetUp();
    }
    Show(list);
    return result;
}

bool PS4_SYSV_ABI OnMoveSelection(u64 list, char up) {
    if (Load<s32>(list + ListState) != ListOpen || Load<u8>(list + ListBusy) != 0) {
        return false;
    }
    const std::array<Row*, GameRows + 1> order = Order(list);
    size_t from = 0;
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i]->selected != 0) {
            from = i;
        }
    }
    for (size_t step = 1; step < order.size(); ++step) {
        Row& to = *order[(from + (up != 0 ? order.size() - step : step)) % order.size()];
        if (to.enabled != 0) {
            order[from]->selected = 0;
            to.selected = 1;
            return true;
        }
    }
    return false;
}

u64 PS4_SYSV_ABI OnUpdateMap(u64 map) {
    if (g_row.handle == 0) {
        Make();
    }
    const u64 list = Load<u64>(map + MapList);
    const u64 input = Load<u64>(Load<u64>(Game(PauseMenu)) + PauseMenuInput);
    const u32 pressed = Load<u32>(input + InputPressed);
    const u32 decide = ButtonBit(DecideButton);
    const bool shown = g_row.enabled != 0 && Load<s32>(list + ListState) == ListOpen;
    const bool back =
        shown && g_row.selected != 0 && Load<u8>(list + ListBusy) == 0 && (pressed & decide) != 0;
    if (shown) {
        PlaceLast();
    }
    if (back) {
        // The quick menu closes as it does for the cancel button.
        Store<u32>(input + InputPressed, (pressed & ~decide) | ButtonBit(CancelButton));
    }
    const u64 result = Core::Recompiled::Call(g_update_map, map);
    if (back) {
        Store<u32>(input + InputPressed, pressed);
    }
    if (g_row.enabled != 0 && Load<s32>(list + ListState) == ListOpen) {
        Tick(list);
    }
    return result;
}

u64 PS4_SYSV_ABI OnEndMap(u64 map) {
    if (g_row.handle != 0) {
        Call<HandleFunction>(EndClip)(g_row.handle);
        Call<FreeFunction>(HeapFree)(Load<u64>(Game(Heap)), g_row.handle);
        g_row = {};
    }
    return Core::Recompiled::Call(g_end_map, map);
}

template <typename Function>
bool Replace(VAddr module_base, const Hooks::Entry& entry, Xbyak::CodeGenerator& c, size_t capacity,
             Function target, Function& original) {
    const void* trampoline = nullptr;
    if (Hooks::Replace(module_base, entry, c, capacity, reinterpret_cast<const void*>(target),
                       &trampoline) != Hooks::Result::Hooked) {
        return false;
    }
    original = reinterpret_cast<Function>(const_cast<void*>(trampoline));
    return true;
}

} // namespace

u64 FindText(u64 texts, const char* key, GraphicsMenu::FindTextFunction find) {
    const size_t index = std::strcmp(key, Keys[1]) == 0 ? 1 : 0;
    std::scoped_lock lock{g_records_mutex};
    if (g_records[index].empty()) {
        const u64 model = Core::Recompiled::Call(find, texts, Models[index]);
        const u64 back = Core::Recompiled::Call(find, texts, BackKey);
        if (model == 0 || back == 0) {
            return 0;
        }
        g_records[index] = MakeRecord(model, reinterpret_cast<const char*>(back + RecordHeader));
    }
    return reinterpret_cast<u64>(g_records[index].data());
}

void AfterDrawClip(u64 handle, u64 context, GraphicsMenu::DrawFunction draw) {
    if (g_row.enabled != 0 && handle == g_first) {
        Core::Recompiled::Call(draw, g_row.handle, context);
    }
}

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    // The map's frame makes the row, so its hook goes on last.
    if (!Replace(module_base, OpenList, c, capacity, &OnOpenList, g_open_list) ||
        !Replace(module_base, EndMap, c, capacity, &OnEndMap, g_end_map) ||
        Hooks::Replace(module_base, MoveSelection, c, capacity,
                       reinterpret_cast<const void*>(&OnMoveSelection)) != Hooks::Result::Hooked ||
        !Replace(module_base, UpdateMap, c, capacity, &OnUpdateMap, g_update_map)) {
        LOG_ERROR(Render_Vulkan, "GR2port: a map menu function is not the expected code");
        return;
    }
    LOG_INFO(Render_Vulkan, "GR2port: the map's quick menu has a Back row");
}

} // namespace Gr2Port::MapMenu
