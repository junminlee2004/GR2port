// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "core/game_check/game_patches.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/field_of_view.h"

#include "graphics/gr2port/graphics_menu.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/menu_kit.h"
#include "graphics/gr2port/menu_settings.h"
#include "graphics/gr2port/page_sliders.h"
#include "graphics/gr2port/renderer.h"
#include "graphics/gr2port/screen_shake.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/ui.h"
#include "graphics/gr2port/ui_capture.h"
#include "graphics/gr2port/window.h"

namespace Gr2Port::GraphicsMenu {

namespace {

using namespace MenuKit;
using MenuSettings::Effect;
using MenuSettings::Setting;
using Settings::Values;

// u64 FUN_0130ebd0(system): places the System Menu's rows once they all loaded; true once they
// are placed.
constexpr Hooks::Entry PlaceRows{0x130ebd0, 6, Hooks::FramePrologue};
// void FUN_013124c0(page): the System Menu page's frame.
constexpr Hooks::Entry SystemFrame{0x13124c0, 6, Hooks::FramePrologue};
// void FUN_01310660(system, mode): slides the System Menu's frame and the shown category's rows.
constexpr Hooks::Entry SlideRows{0x1310660, 6, Hooks::FramePrologue};
// void FUN_0130d290(system): ends the System Menu's clips and rows.
constexpr Hooks::Entry EndSystem{0x130d290, 6, Hooks::FramePrologue};

// void FUN_01716410(vector, count): reserves a vector of u32.
constexpr VAddr Reserve = 0x1716410;
// void FUN_01306fd0(row): finishes a System Menu row once its clip loaded.
constexpr VAddr RowLoaded = 0x1306fd0;
// void FUN_01307660(row): ends a row's clip handle and frees its node list; the row stays.
constexpr VAddr EndRow = 0x1307660;
// void FUN_01307790(row, mode): plays a row's slide: in, out, back to rest or the press.
constexpr VAddr AnimateRow = 0x1307790;
// void FUN_01307bc0(row, char shown) and FUN_01307c20(row, char selected)
constexpr VAddr ShowRow = 0x1307bc0;
constexpr VAddr SelectRow = 0x1307c20;
// void FUN_013110e0(system, category): shows a category's rows and its header. Category 6 has no
// rows and gives the header of a sub-page.
constexpr VAddr ShowCategory = 0x13110e0;
// bool FUN_01310bd0(system, mode): whether the slide of the mode still plays.
constexpr VAddr Sliding = 0x1310bd0;
// void FUN_012fcb30(pause menu, page): asks the pause menu for a page; -1 closes the menu.
constexpr VAddr OpenPage = 0x12fcb30;
// void FUN_0130ddb0(system): hands the values of the game's own System pages to the game.
constexpr VAddr KeepValues = 0x130ddb0;
constexpr u32 CanvasWidth = 1920;
constexpr u32 CanvasHeight = 1080;
// The object every System page shares, and the story: "crow" in Raven's Choice.
constexpr VAddr SystemObject = 0x1eee210;
constexpr VAddr Story = 0x1c80890;
// The game's names: the row clip, its text slots and its button prompts.
constexpr VAddr RowAsset = 0x18f3e7d;
constexpr VAddr Text01 = 0x18f7194;
constexpr VAddr Text02 = 0x18f719b;
constexpr VAddr Text03 = 0x18f3e76;
constexpr VAddr CircleSlot = 0x18f72d1;
constexpr VAddr CrossSlot = 0x18f72df;
// The class of a System Menu row.
constexpr VAddr RowClass = 0x1ae7d40;

// The System object: the clip handles of its layout and header, the System Menu's rows, every
// row, whether a page change keeps the object, the category it shows, and its load: 2 once its
// clips loaded, 3 once its rows are placed.
constexpr u64 SystemLayout = 0x00;
constexpr u64 SystemHeader = 0x08;
constexpr u64 SystemListFirst = 0x30;
constexpr u64 SystemListLast = 0x38;
constexpr u64 SystemRows = 0xf0;
constexpr u64 SystemKeep = 0x108;
constexpr u64 SystemCategory = 0x10c;
constexpr u64 SystemLoad = 0x130;
constexpr s32 SystemClipsLoaded = 2;
constexpr s32 MenuCategory = 0;
constexpr s32 PageCategory = 6;

// The System Menu page: its state, its wait for a save, and whether it runs.
constexpr u64 PageState = 0x08;
constexpr u64 PageSaveWait = 0x30;
constexpr u64 PageActive = 0x31;
constexpr s32 PageEnter = 0;
constexpr s32 PageInput = 2;
constexpr s32 PageClosing = 5;

// A System Menu row. Its length, from 0 to 1, widens its text from 370 to 470 pixels.
constexpr size_t RowBytes = 0x48;
constexpr u64 RowKind = 0x08;
constexpr u64 RowHandle = 0x10;
constexpr u64 RowNodeList = 0x18;
constexpr u64 RowLoad = 0x38;
constexpr u64 RowSelected = 0x3d;
constexpr u64 RowCaptioned = 0x3f;
constexpr u64 RowLength = 0x44;
// Whether a row is disabled. FUN_01306fd0 shows it by the shown flag of the row's cover node.
constexpr u64 RowDisabled = 0x40;
constexpr size_t CoverNode = 5;
constexpr u64 NodeShown = 0xc4;
constexpr s32 RowButton = 1;
constexpr s32 RowLoading = 1;
constexpr s32 RowReady = 2;
constexpr u64 RowNodes = 6;
constexpr float TextWidth = 370.0f;
constexpr float CaptionWidth = 580.0f;
// A row's slides, as FUN_01307790 and FUN_01310660 take them.
constexpr u32 SlideIn = 0;
constexpr u32 SlideOut = 1;
constexpr u32 SlideRest = 2;
constexpr u32 Press = 3;
// Track 0 moves the row's control node. A press plays its animation 6 and track 4's animation 0.
constexpr size_t ControlTrack = 0;
constexpr size_t PressAnimation = 6;
constexpr size_t PressSecondTrack = 4;

// A clip's text bindings.
constexpr u64 ClipBindings = 0x08;
// An attached text: the canvas pixel it draws from, from the left and down from the top, and
// whether its next draw shows it. Its clip handle's frame sets them from the text's node.
constexpr u64 TextCanvasX = 0xc0;
constexpr u64 TextCanvasY = 0xc4;
constexpr u64 TextShown = 0x167;
// A load request: its references, its callback and the callback's argument.
constexpr u64 RequestBytes = 0x18;
constexpr u64 RequestCallback = 0x08;
constexpr u64 RequestArgument = 0x10;

constexpr u32 DecideSound = 0x8bed3ae5;
constexpr u32 UpSound = 0xda16c583;
constexpr u32 DownSound = 0x33f3f50e;
constexpr u32 BackSound = 0x2b97730d;
// The sound of a choice the player cannot make, as of a locked replay mission.
constexpr u32 UnavailableSound = 0xafefb228;

// The System Menu has 6 rows, 5 in Raven's Choice, which lacks Photo Mode Settings.
constexpr size_t ListRows = 6;

// The page's first row and the step to the next, in layout units, and those of the System Menu's
// own places 1 and 2.
constexpr size_t OnScreen = 5;
constexpr float FirstY = 3.05f;
constexpr float RowStep = -1.6f;
constexpr float PlaceY = 2.10f;
constexpr float PlaceStep = -0.84f;
// A row's first two attached texts are its value, which draws ValueRise canvas pixels above its
// node, on the row's plate.
constexpr size_t ValueTexts = 2;
constexpr float ValueRise = 56.0f;

// A layout unit is 100 canvas pixels, from the canvas's middle, with y upwards.
constexpr float UnitPixels = 100.0f;
// The scroll bar, in canvas pixels on a 16:9 screen: its middle BarRight right of the rows', from
// BarAbove over the first row to BarBelow under the last. The thumb follows the page in ThumbTime
// seconds.
constexpr float BarRight = 330.0f;
constexpr float BarWidth = 10.0f;
constexpr float BarAbove = 58.0f;
constexpr float BarBelow = 52.0f;
constexpr float MinThumb = 48.0f;
constexpr float ThumbTime = 0.06f;
// The message about the next start darkens the page under it.
constexpr float NoticeOpacity = 0.12f;
// The tip, in canvas pixels on a 16:9 screen: TipGap right of the scroll bar, from the bar's top
// but no higher than TipTop, below the gem counter's bolt, to TipMargin from the right edge. Its
// caption and text draw at TipHeadingScale and TipBodyScale of the rows' captions.
constexpr float TipGap = 40.0f;
constexpr float TipTop = 220.0f;
constexpr float TipMargin = 80.0f;
constexpr float TipHeadingScale = 1.1f;
constexpr float TipHeadingSpace = 16.0f;
constexpr float TipBodyScale = 0.8f;

// The frames to wait for the rows' clips before the menu gives up on them.
constexpr u32 LoadFrames = 600;

constexpr u32 NvidiaVendor = 0x10de;

constexpr u32 Hash(std::string_view name) {
    u32 hash = 0x811c9dc5;
    for (const char character : name) {
        hash = (hash ^ static_cast<u8>(character)) * 0x01000193;
    }
    return hash;
}

constexpr u32 FirstPlace = Hash("loc_btn_1_1");
constexpr u32 SecondPlace = Hash("loc_btn_1_2");
// The System Menu's empty place: the seventh, and in Raven's Choice the sixth.
constexpr u32 SeventhPlace = Hash("loc_btn_1_7");
constexpr u32 SixthPlace = Hash("loc_btn_1_6");
constexpr u32 HeaderText = Hash("loc_text_02");
static_assert(SeventhPlace == 0xd3d074c0 && HeaderText == 0x75aafd08);

constexpr char EntryKey[] = "gr2port_gfx_menu_1";
constexpr char EntrySelectedKey[] = "gr2port_gfx_menu_2";
constexpr char HeaderKey[] = "gr2port_gfx_header";
constexpr char NoticeKey[] = "gr2port_gfx_restart";
constexpr std::string_view LabelPrefix = "gr2port_gfx_l_";
// A value's style: the first for a row's first text slot, which the selected look shows, the
// second for its second, which the plain look shows.
constexpr std::string_view SelectedValuePrefix = "gr2port_gfx_v1_";
constexpr std::string_view PlainValuePrefix = "gr2port_gfx_v2_";
// The rows' own text slots stay empty, since a clip lays them out only once. The texts that
// show are attached to the rows' nodes, and take new keys.
constexpr std::string_view BlankPrefix = "gr2port_gfx_blank_";
// A setting's tip, in the style of the rows' captions, by the setting's caption.
constexpr std::string_view TipPrefix = "gr2port_gfx_tip_";

constexpr char Title[] = "Graphics Settings";
constexpr char Notice[] = "Some changes take effect the next time the game starts.";
constexpr char EffectsTitle[] = "Effect on performance:";

using HandleFunction = void PS4_SYSV_ABI (*)(u64 handle);
using BindFunction = void PS4_SYSV_ABI (*)(u64 bindings, const char* slot, const char* key);
using WidthFunction = void PS4_SYSV_ABI (*)(float width, u64 bindings, const char* key);
using LoadFunction = void PS4_SYSV_ABI (*)(u64 request, u64 clip, const char* asset,
                                           const char* name);
using ReserveFunction = void PS4_SYSV_ABI (*)(u64 vector, u64 count);
using RowFunction = void PS4_SYSV_ABI (*)(u64 row);
using RowFlagFunction = void PS4_SYSV_ABI (*)(u64 row, u8 flag);
using RowModeFunction = void PS4_SYSV_ABI (*)(u64 row, u32 mode);
using CanvasFunction = void PS4_SYSV_ABI (*)(u64 clip, u64 canvas, u32 zero, u32 width, u32 height);
using SystemFunction = void PS4_SYSV_ABI (*)(u64 system);
using SystemModeFunction = void PS4_SYSV_ABI (*)(u64 system, u32 mode);
using SystemTestFunction = u8 PS4_SYSV_ABI (*)(u64 system, u32 mode);
using PlaceFunction = u64 PS4_SYSV_ABI (*)(u64 system);
using PageFunction = void PS4_SYSV_ABI (*)(u64 page);
using OpenPageFunction = void PS4_SYSV_ABI (*)(u64 menu, s32 page);
using AttachFunction = u64 PS4_SYSV_ABI (*)(u64 handle, u32 node, u32 index);
using SetKeyFunction = void PS4_SYSV_ABI (*)(u64 text, const char* key);
using AlignFunction = s32 PS4_SYSV_ABI (*)(u64 heap, u64* block, u64 alignment, u64 size);
using FreeFunction = void PS4_SYSV_ABI (*)(u64 heap, u64 block);

constexpr std::array<const char*, 5> EffectNames{"", "No Effect", "Minor", "Moderate", "Major"};
// The parts a setting's effects are on, in their order.
constexpr std::array<const char*, 3> EffectParts{"GPU", "VRAM", "CPU"};

// The name of the setting's choice in values.
std::string NameOf(const Setting& setting, const Values& values) {
    const std::vector<std::string> names = setting.names(values);
    const int choice = setting.get(values);
    return choice >= 0 && choice < static_cast<int>(names.size()) ? names[choice] : std::string{};
}

// One more System Menu row: its object, which the game takes as one of its own; the keys its clip
// was made with, which the game reads until the row loaded; its attached texts and their keys: the
// value's selected and plain look and the caption; and the node it hangs from on the page.
struct OwnRow {
    alignas(32) std::array<u8, RowBytes> object{};
    std::array<std::string, 3> made_keys;
    std::array<u64, 3> texts{};
    std::array<std::string, 3> keys;
    Node place{};
    bool made = false;
    bool hung = false;
};

enum class Phase {
    // The System Menu shows its rows and the Graphics Settings row.
    List,
    // The Graphics Settings row plays its press.
    Pressing,
    // The System Menu's rows slide out.
    Leaving,
    // The page slides in.
    Opening,
    // The page takes input.
    Input,
    // The message about the next start is open.
    Notice,
    // The page slides out before the System Menu comes back.
    Backing,
    // The pause menu closes.
    Closing,
};

PlaceFunction g_place_rows = nullptr;
PageFunction g_system_frame = nullptr;
SystemModeFunction g_slide_rows = nullptr;
SystemFunction g_end_system = nullptr;

// The System object the rows belong to, and the frames its rows have loaded for.
u64 g_system = 0;
u32 g_load_frames = 0;
// A row that never loaded keeps its memory for the rest of the session, and the menu stays away.
bool g_broken = false;

OwnRow g_entry;
std::array<OwnRow, OnScreen> g_slots;

Phase g_phase = Phase::List;
bool g_close_after_notice = false;
// The settings the game started with, the ones the page shows, and those as the page opened.
Values g_started;
Values g_values;
Values g_opened;
// The setting the cursor is on, and the first setting on screen.
int g_cursor = 0;
int g_top = 0;
// The scroll bar's thumb's place down its track, from 0 to 1, and when it last moved; under 0
// while the page is not open.
float g_thumb = -1.0f;
std::chrono::steady_clock::time_point g_thumb_time;
// On a screen that is not 16:9 the game stretches its canvas, and the rows' plates keep their
// shape: the scale of a plate's width on the stretched canvas.
float g_plate_scale = 1.0f;
std::atomic<u64> g_saves{0};

std::mutex g_records_mutex;
std::map<std::string, std::vector<u8>, std::less<>> g_records;

// Each setting's tip once it showed: its wrapped text with the effects below it, which
// g_records_mutex guards, its caption's size at scale 1, and the caption's scale.
struct TipText {
    std::string body;
    std::array<float, 2> heading_size{};
    float heading_scale = 0.0f;
};
std::vector<TipText> g_tips(MenuSettings::All().size());

// The tip's left, top and width in canvas pixels, and its opacity, 0 while it hides.
struct TipPlace {
    float left = 0.0f;
    float top = 0.0f;
    float width = 0.0f;
    float opacity = 0.0f;
};
TipPlace g_tip_place;

// The scale of a plate's width on the canvas. Where the screen drawing keeps its 16:9 shape, the
// fit squeezes the canvas but not the plates; on a taller screen the texts spread to stay on
// them.
float PlateScale() {
    return Ui::FitsScreen() ? std::max(1.0f, g_plate_scale) : g_plate_scale;
}

// As PlateScale, a plate's height on the canvas: 1 where the game stretches its canvas.
float PlateHeightScale() {
    return Ui::FitsScreen() ? std::max(1.0f, g_plate_scale) : 1.0f;
}

// A canvas height spread about the canvas's middle by PlateHeightScale.
float PlateY(float y) {
    return 0.5f * CanvasHeight + (y - 0.5f * CanvasHeight) * PlateHeightScale();
}

VAddr Object(const OwnRow& row) {
    return reinterpret_cast<VAddr>(row.object.data());
}

u64 HandleOf(const OwnRow& row) {
    return Load<u64>(Object(row) + RowHandle);
}

u64 ClipOf(const OwnRow& row) {
    const u64 handle = HandleOf(row);
    return handle != 0 ? Load<u64>(handle + HandleClip) : 0;
}

bool Loaded(const OwnRow& row) {
    return row.made && Load<s32>(Object(row) + RowLoad) == RowReady;
}

bool Selected(u64 row) {
    return Load<u8>(row + RowSelected) != 0;
}

void Select(u64 row, bool selected) {
    Call<RowFlagFunction>(SelectRow)(row, selected ? 1 : 0);
}

bool Raven() {
    return std::strcmp(reinterpret_cast<const char*>(Game(Story)), "crow") == 0;
}

// The System Menu's own rows, in their order.
std::vector<u64> MenuRows(u64 system) {
    std::vector<u64> rows;
    const u64 first = Load<u64>(system + SystemListFirst);
    const u64 last = Load<u64>(system + SystemListLast);
    const size_t count = std::min<size_t>((last - first) / 8, ListRows - (Raven() ? 1 : 0));
    for (size_t i = 0; i < count; ++i) {
        if (const u64 row = Load<u64>(first + i * 8); row != 0) {
            rows.push_back(row);
        }
    }
    return rows;
}

// Makes a row as the System Menu makes its own: its clip shows keys[0], keys[1] while selected
// and the caption keys[2], at a length from 0 to 1.
bool MakeRow(OwnRow& row, const std::array<std::string, 3>& keys, float length) {
    const VAddr object = Object(row);
    row.object = {};
    row.made_keys = keys;
    row.keys = {};
    row.texts = {};
    row.hung = false;
    const u64 heap = Load<u64>(Game(Heap));
    u64 request = 0;
    if (Call<AlignFunction>(HeapAlign)(heap, &request, 0x20, RequestBytes) != 0 || request == 0) {
        return false;
    }
    Store<s32>(request, 1);
    Store<u64>(request + RequestCallback, 0);
    Store<u64>(request + RequestArgument, 0);
    Store<u64>(object, Game(RowClass));
    Store<s32>(object + RowKind, RowButton);
    Call<HandleFunction>(MakeHandle)(object + RowHandle);
    Store<float>(object + RowLength, length);
    const u64 clip = ClipOf(row);
    if (clip == 0) {
        Call<FreeFunction>(HeapFree)(heap, request);
        return false;
    }
    const auto bind = Call<BindFunction>(BindText);
    const auto width = Call<WidthFunction>(BindWidth);
    const u64 bindings = clip + ClipBindings;
    const float text_width = length * 100.0f + TextWidth;
    bind(bindings, reinterpret_cast<const char*>(Game(Text01)), row.made_keys[0].c_str());
    width(text_width, bindings, row.made_keys[0].c_str());
    bind(bindings, reinterpret_cast<const char*>(Game(Text02)), row.made_keys[1].c_str());
    width(text_width, bindings, row.made_keys[1].c_str());
    if (!row.made_keys[2].empty()) {
        bind(bindings, reinterpret_cast<const char*>(Game(Text03)), row.made_keys[2].c_str());
        width(CaptionWidth, bindings, row.made_keys[2].c_str());
        Store<u8>(object + RowCaptioned, 1);
    }
    if (Load<u32>(Game(DecideButton)) != 1) {
        bind(bindings, reinterpret_cast<const char*>(Game(CircleSlot)),
             reinterpret_cast<const char*>(Game(CrossSlot)));
    }
    const char* const asset = reinterpret_cast<const char*>(Game(RowAsset));
    Call<LoadFunction>(LoadClip)(request, clip, asset, asset);
    Call<ReserveFunction>(Reserve)(object + RowNodeList, RowNodes);
    Store<s32>(object + RowLoad, RowLoading);
    Store<u64>(request + RequestCallback, Game(RowLoaded));
    Store<u64>(request + RequestArgument, object);
    // The last reference to the request runs its callback and frees it.
    if (std::atomic_ref<s32>{*reinterpret_cast<s32*>(request)}.fetch_sub(1) == 1) {
        Call<RowFunction>(RowLoaded)(object);
        Call<FreeFunction>(HeapFree)(heap, request);
    }
    row.made = true;
    return true;
}

// Ends a row's clip. A row whose clip still loads would take the load's callback after its end,
// so it keeps its memory and the menu stays away.
void End(OwnRow& row) {
    if (!row.made) {
        return;
    }
    if (!Loaded(row)) {
        g_broken = true;
        return;
    }
    Call<RowFunction>(EndRow)(Object(row));
    row.made = false;
    row.hung = false;
    row.texts = {};
}

// The caption's node in the node list FUN_01306fd0 fills: the root, the selected look, the plain
// look, the caption, the circle and the disabled cover.
constexpr size_t CaptionNode = 3;

// Attaches the row's texts: its value twice to the node its slide moves, its caption to the
// caption's node.
void AttachTexts(OwnRow& row) {
    const u64 handle = HandleOf(row);
    const Track* const tracks = Load<const Track*>(handle + HandleFirstTrack);
    const u64 nodes = Load<u64>(Object(row) + RowNodeList + 8);
    const u32 control = tracks[ControlTrack].node;
    const std::array<AttachedText, 3> places{{
        {control, 0, 0},
        {control, 1, 0},
        {Load<u32>(nodes + CaptionNode * sizeof(u32)), 0, 0},
    }};
    for (size_t i = 0; i < row.texts.size(); ++i) {
        const u64 entry = Call<AttachFunction>(AttachText)(handle, places[i].node, places[i].index);
        row.texts[i] = entry != 0 ? Load<u64>(entry + 8) : 0;
    }
}

// After a row's frame: lifts its value onto its plate, shows the value of its look, and keeps
// the caption over the plate's end.
void PlaceTexts(const OwnRow& row) {
    const bool selected = Selected(Object(row));
    for (size_t i = 0; i < ValueTexts; ++i) {
        const u64 text = row.texts[i];
        if (text == 0) {
            continue;
        }
        Store<float>(text + TextCanvasY, PlateY(Load<float>(text + TextCanvasY) - ValueRise));
        if ((i == 0) != selected) {
            Store<u8>(text + TextShown, 0);
        }
    }
    if (const u64 caption = row.texts[ValueTexts]; caption != 0) {
        const float middle = 0.5f * CanvasWidth + row.place.world[12] * UnitPixels;
        Store<float>(caption + TextCanvasX,
                     middle + (Load<float>(caption + TextCanvasX) - middle) * PlateScale());
        Store<float>(caption + TextCanvasY, PlateY(Load<float>(caption + TextCanvasY)));
    }
}

void SetText(OwnRow& row, size_t index, std::string key) {
    if (row.keys[index] == key) {
        return;
    }
    if (row.texts[index] == 0) {
        return;
    }
    row.keys[index] = std::move(key);
    Call<SetKeyFunction>(SetTextKey)(row.texts[index], row.keys[index].c_str());
}

// The keys of a setting's value for the selected look and for the plain one, and of its caption.
std::array<std::string, 3> KeysOf(const Setting& setting, const Values& values) {
    const std::string name = NameOf(setting, values);
    return {std::string{SelectedValuePrefix} + name, std::string{PlainValuePrefix} + name,
            std::string{LabelPrefix} + setting.label};
}

// Shows the row disabled or not, as FUN_01306fd0 shows a System Menu row that is.
void Cover(OwnRow& row, bool disabled) {
    Store<u8>(Object(row) + RowDisabled, disabled ? 1 : 0);
    const u64 clip = ClipOf(row);
    const u32 node = Load<u32>(Load<u64>(Object(row) + RowNodeList + 8) + CoverNode * sizeof(u32));
    if (clip != 0 && node != NoNode) {
        Store<float>(Load<u64>(clip + ClipNodes) + u64{node} * sizeof(Node) + NodeShown,
                     disabled ? 1.0f : 0.0f);
    }
}

// Shows the settings from the first one on screen in the page's rows.
void ShowSettings() {
    for (size_t i = 0; i < g_slots.size(); ++i) {
        OwnRow& slot = g_slots[i];
        if (!Loaded(slot)) {
            continue;
        }
        const int setting = g_top + static_cast<int>(i);
        std::array<std::string, 3> keys = KeysOf(MenuSettings::All()[setting], g_values);
        for (size_t text = 0; text < keys.size(); ++text) {
            SetText(slot, text, std::move(keys[text]));
        }
        Cover(slot, !MenuSettings::Available(MenuSettings::All()[setting], g_values));
    }
}

// Selects the cursor's row.
void ShowCursor() {
    for (size_t i = 0; i < g_slots.size(); ++i) {
        if (Loaded(g_slots[i])) {
            const bool selected = g_top + static_cast<int>(i) == g_cursor;
            if (Selected(Object(g_slots[i])) != selected) {
                Select(Object(g_slots[i]), selected);
            }
        }
    }
}

// Hangs the Graphics Settings row from the System Menu's empty place below its rows.
void HangEntry(u64 system) {
    const u64 layout = Load<u64>(Load<u64>(system + SystemLayout) + HandleClip);
    const u32 node = FindNode(layout, Raven() ? SixthPlace : SeventhPlace);
    const u64 clip = ClipOf(g_entry);
    if (node == NoNode || clip == 0) {
        return;
    }
    Store<u64>(clip + ClipParent, Load<u64>(layout + ClipNodes) + u64{node} * sizeof(Node));
    Call<CanvasFunction>(SetCanvas)(clip, Game(Canvas), 0, CanvasWidth, CanvasHeight);
    Call<RowFlagFunction>(ShowRow)(Object(g_entry), 1);
    g_entry.hung = true;
}

void HangSlots() {
    // FUN_013df9d0 takes its canvas transform from the place the clip hangs from, so the places
    // hold their positions before it runs.
    for (OwnRow& slot : g_slots) {
        const u64 clip = ClipOf(slot);
        if (!Loaded(slot) || clip == 0) {
            continue;
        }
        Store<u64>(clip + ClipParent, reinterpret_cast<u64>(&slot.place));
        Call<CanvasFunction>(SetCanvas)(clip, Game(Canvas), 0, CanvasWidth, CanvasHeight);
        Call<RowFlagFunction>(ShowRow)(Object(slot), 1);
        AttachTexts(slot);
        slot.hung = true;
    }
}

// Places the page's rows from the System Menu's first two places, which move with its layout.
void PlaceSlots(u64 system) {
    const u64 layout = Load<u64>(Load<u64>(system + SystemLayout) + HandleClip);
    const u32 first = FindNode(layout, FirstPlace);
    const u32 second = FindNode(layout, SecondPlace);
    if (first == NoNode || second == NoNode) {
        return;
    }
    const Node* const nodes = Load<const Node*>(layout + ClipNodes);
    const Node& top = nodes[first];
    const Node& next = nodes[second];
    for (size_t i = 0; i < g_slots.size(); ++i) {
        Node& place = g_slots[i].place;
        std::memcpy(&place, &top, sizeof(Node));
        const float steps = (FirstY + RowStep * static_cast<float>(i) - PlaceY) / PlaceStep;
        for (size_t axis = 12; axis < 15; ++axis) {
            place.world[axis] += (next.world[axis] - top.world[axis]) * steps;
        }
    }
}

void MakeRows(u64 system) {
    const std::vector<u64> rows = MenuRows(system);
    const float length = rows.empty() ? 0.0f : Load<float>(rows.front() + RowLength);
    bool made = MakeRow(g_entry, {EntryKey, EntrySelectedKey, ""}, length);
    for (size_t i = 0; i < g_slots.size(); ++i) {
        made = made && MakeRow(g_slots[i],
                               {std::string{BlankPrefix} + "1", std::string{BlankPrefix} + "2",
                                std::string{BlankPrefix} + "3"},
                               1.0f);
    }
    if (!made) {
        LOG_ERROR(Render_Vulkan, "GR2port: the Graphics Settings rows could not be made");
        g_broken = true;
    }
    PageSliders::MakeRows(system);
    g_system = system;
    g_load_frames = 0;
}

bool RowsLoaded() {
    return Loaded(g_entry) && std::ranges::all_of(g_slots, &Loaded) && PageSliders::RowsLoaded();
}

void Animate(u64 row, u32 mode) {
    Call<RowModeFunction>(AnimateRow)(row, mode);
}

void PS4_SYSV_ABI OnSlideRows(u64 system, u32 mode) {
    const bool own = system == g_system && g_entry.hung;
    const s32 category = Load<s32>(system + SystemCategory);
    // The System Menu selects its first row when it opens again; the cursor stays on the
    // Graphics Settings row.
    if (own && category == MenuCategory && mode == SlideIn && Selected(Object(g_entry))) {
        for (const u64 row : MenuRows(system)) {
            if (Selected(row)) {
                Select(row, false);
            }
        }
    }
    PageSliders::BeforeSlide(system, mode);
    Core::Recompiled::Call(g_slide_rows, system, mode);
    PageSliders::Slide(system, mode);
    if (!own || mode > SlideRest) {
        return;
    }
    if (category == MenuCategory) {
        Animate(Object(g_entry), mode);
    } else if (category == PageCategory && g_phase != Phase::List) {
        for (const OwnRow& slot : g_slots) {
            if (slot.hung) {
                Animate(Object(slot), mode);
            }
        }
    }
}

bool Slides(u64 system, u32 mode) {
    return Call<SystemTestFunction>(Sliding)(system, mode) != 0;
}

// Sets the page's header: the header of a sub-page, with the page's title.
void ShowHeader(u64 system) {
    const u64 header = Load<u64>(system + SystemHeader);
    const u32 node = FindNode(Load<u64>(header + HandleClip), HeaderText);
    if (node == NoNode) {
        return;
    }
    if (const u64 entry = Call<AttachFunction>(AttachText)(header, node, 0); entry != 0) {
        Call<SetKeyFunction>(SetTextKey)(Load<u64>(entry + 8), HeaderKey);
    }
}

void OpenGraphicsPage(u64 system) {
    g_values = Settings::Get();
    g_opened = g_values;
    ShowSettings();
    ShowCursor();
    Call<SystemModeFunction>(ShowCategory)(system, PageCategory);
    ShowHeader(system);
    OnSlideRows(system, SlideIn);
    g_phase = Phase::Opening;
}

void Move(int step) {
    const int count = MenuSettings::ListedCount();
    const int shown = static_cast<int>(g_slots.size());
    g_cursor = (g_cursor + step + count) % count;
    const int top = std::clamp(g_top, g_cursor - shown + 1, g_cursor);
    if (top != g_top) {
        g_top = top;
        ShowSettings();
    }
    ShowCursor();
    Sound(step > 0 ? DownSound : UpSound);
}

// Steps the cursor's setting to its next or previous choice. If wrap is true, a step past an end
// goes to the other one.
void Change(int step, bool wrap) {
    const Setting& setting = MenuSettings::All()[g_cursor];
    if (!MenuSettings::Available(setting, g_values)) {
        Sound(UnavailableSound);
        return;
    }
    const int count = MenuSettings::CycleCount(setting, g_values);
    const int choice = setting.get(g_values);
    int next = choice >= count ? (step > 0 ? 0 : count - 1) : choice + step;
    if (next < 0 || next >= count) {
        if (!wrap) {
            return;
        }
        next = (next + count) % count;
    }
    setting.set(g_values, next);
    // The picture shows its contrast and saturation as they change, before the page is left.
    Ui::SetContrastSaturation(g_values.display.contrast, g_values.display.saturation);
    ShowSettings();
    Sound(step > 0 ? UpSound : DownSound);
}

// The fields the page changes, from values into stored, and the preset they match.
void CopyPage(const Values& values, Values& stored) {
    const bool pass_times = stored.graphics.pass_times;
    stored.graphics = values.graphics;
    stored.graphics.pass_times = pass_times;
    stored.game.aspect = values.game.aspect;
    stored.game.render_size = values.game.render_size;
    stored.game.render_internal = values.game.render_internal;
    stored.game.dynamic_resolution = values.game.dynamic_resolution;
    stored.game.frame_rate = values.game.frame_rate;
    stored.display.vsync = values.display.vsync;
    stored.display.hdr = values.display.hdr;
    stored.display.hdr_peak_nits = values.display.hdr_peak_nits;
    stored.display.hdr_paper_white_nits = values.display.hdr_paper_white_nits;
    stored.display.contrast = values.display.contrast;
    stored.display.saturation = values.display.saturation;
    stored.display.fullscreen = values.display.fullscreen;
    stored.display.exclusive = values.display.exclusive;
    stored.display.automatic_size = values.display.automatic_size;
    stored.display.width = values.display.width;
    stored.display.height = values.display.height;
    stored.graphics.preset = std::string(Settings::MatchPreset(stored.game, stored.graphics));
}

bool Differ(const Values& a, const Values& b) {
    return std::ranges::any_of(MenuSettings::All(), [&](const Setting& setting) {
        return setting.get(a) != setting.get(b);
    });
}

// Saves the page's settings on a thread of its own, unless a later save follows, and gives the
// renderer those it takes while the game runs.
void Save(const Values& values) {
    const u64 number = g_saves.fetch_add(1) + 1;
    std::thread([values, number] {
        if (g_saves.load() != number) {
            return;
        }
        if (Settings::Update([&](Values& stored) { CopyPage(values, stored); })) {
            LOG_INFO(Render_Vulkan, "GR2port: the graphics settings are saved");
        }
        FieldOfView::Set(values.graphics.field_of_view);
        ScreenShake::Set(values.graphics.screen_shake);
        Window::Apply();
        Renderer::SettingsChanged();
    }).detach();
}

// Whether this visit changed a setting the renderer does not take while the game runs.
bool NeedsNotice() {
    const Values live = Renderer::Live(g_started, g_values);
    return std::ranges::any_of(MenuSettings::All(), [&](const Setting& setting) {
        const int choice = setting.get(g_values);
        return choice != setting.get(live) && choice != setting.get(g_opened);
    });
}

void Close(u64 page, u64 system) {
    Sound(BackSound);
    Call<OpenPageFunction>(OpenPage)(Load<u64>(Game(PauseMenu)), -1);
    OnSlideRows(system, SlideOut);
    Store<u8>(system + SystemKeep, 1);
    Store<s32>(page + PageState, PageClosing);
    Call<SystemFunction>(KeepValues)(system);
    Store<u8>(page + PageSaveWait, 0);
    g_phase = Phase::Closing;
}

void Back(u64 system) {
    Sound(BackSound);
    OnSlideRows(system, SlideOut);
    g_phase = Phase::Backing;
}

void Leave(u64 page, u64 system, bool close) {
    if (Differ(g_values, g_opened)) {
        Save(g_values);
    }
    if (NeedsNotice()) {
        OpenDialog(NoticeKey, 0, -1);
        g_close_after_notice = close;
        g_phase = Phase::Notice;
        return;
    }
    if (close) {
        Close(page, system);
    } else {
        Back(system);
    }
}

void TakeInput(u64 page, u64 system, u64 input) {
    if (Load<u8>(input + InputEnabled) == 0) {
        return;
    }
    const u32 pressed = Load<u32>(input + InputPressed);
    const u32 held = Load<u32>(input + InputHeld);
    const u32 repeated = Load<u32>(input + InputRepeated);
    // With both directions of an axis held, the axis moves nothing.
    const bool vertical = (held & UpButtons) == 0 || (held & DownButtons) == 0;
    const bool horizontal = (held & LeftButtons) == 0 || (held & RightButtons) == 0;
    if ((pressed & OptionsButton) != 0) {
        Leave(page, system, true);
    } else if ((pressed & ButtonBit(CancelButton)) != 0) {
        Leave(page, system, false);
    } else if ((pressed & ButtonBit(DecideButton)) != 0) {
        Change(1, true);
    } else if (vertical && (repeated & DownButtons) != 0) {
        Move(1);
    } else if (vertical && (repeated & UpButtons) != 0) {
        Move(-1);
    } else if (horizontal && (repeated & RightButtons) != 0) {
        Change(1, (pressed & RightButtons) != 0);
    } else if (horizontal && (repeated & LeftButtons) != 0) {
        Change(-1, (pressed & LeftButtons) != 0);
    }
}

// Moves the selection onto the Graphics Settings row and off it before the page reads its input,
// and starts the press when the row is chosen. True when the page must not see this input.
bool Steer(u64 page, u64 system, u64 input) {
    if (Load<s32>(page + PageState) != PageInput || Load<u8>(input + InputEnabled) == 0) {
        return false;
    }
    const u32 pressed = Load<u32>(input + InputPressed);
    if ((pressed & (OptionsButton | ButtonBit(CancelButton))) != 0) {
        return false;
    }
    const std::vector<u64> rows = MenuRows(system);
    if (rows.empty()) {
        return false;
    }
    const u32 held = Load<u32>(input + InputHeld);
    const u32 repeated = Load<u32>(input + InputRepeated);
    const bool vertical = (held & UpButtons) == 0 || (held & DownButtons) == 0;
    const bool up = vertical && (repeated & UpButtons) != 0;
    const bool down = vertical && (repeated & DownButtons) != 0;
    const bool decide = (pressed & ButtonBit(DecideButton)) != 0;
    const u64 entry = Object(g_entry);
    const auto move = [](u64 from, u64 to, u32 sound) {
        Select(from, false);
        Select(to, true);
        Sound(sound);
        return true;
    };
    if (Selected(entry)) {
        if (decide) {
            Animate(entry, Press);
            Sound(DecideSound);
            g_phase = Phase::Pressing;
            return true;
        }
        if (down) {
            return move(entry, rows.front(), DownSound);
        }
        if (up) {
            return move(entry, rows.back(), UpSound);
        }
        return false;
    }
    if (decide) {
        return false;
    }
    if (down && Selected(rows.back())) {
        return move(rows.back(), entry, DownSound);
    }
    if (up && Selected(rows.front())) {
        return move(rows.front(), entry, UpSound);
    }
    return false;
}

// The page's frame ahead of the System Menu page's own. True when that page must not see this
// frame's input.
bool Run(u64 page, u64 system, u64 input) {
    switch (g_phase) {
    case Phase::List:
        return Steer(page, system, input);
    case Phase::Pressing: {
        const u64 handle = HandleOf(g_entry);
        if (!Playing(handle, ControlTrack, PressAnimation) &&
            !Playing(handle, PressSecondTrack, 0)) {
            OnSlideRows(system, SlideOut);
            g_phase = Phase::Leaving;
        }
        return true;
    }
    case Phase::Leaving:
        if (!Slides(system, SlideOut)) {
            OpenGraphicsPage(system);
        }
        return true;
    case Phase::Opening:
        if (!Slides(system, SlideIn)) {
            g_phase = Phase::Input;
        }
        return true;
    case Phase::Input:
        TakeInput(page, system, input);
        return true;
    case Phase::Notice:
        if (Answer() >= 0) {
            if (g_close_after_notice) {
                Close(page, system);
            } else {
                Back(system);
            }
        }
        return true;
    case Phase::Backing:
        if (!Slides(system, SlideOut)) {
            Store<s32>(page + PageState, PageEnter);
            g_phase = Phase::List;
        }
        return true;
    case Phase::Closing:
        return true;
    }
    return false;
}

// A row's opacity: its place's, which the System Menu's slides fade, times its own slide's.
float Opacity(const OwnRow& row) {
    const u64 handle = HandleOf(row);
    const u64 clip = handle != 0 ? Load<u64>(handle + HandleClip) : 0;
    if (clip == 0) {
        return 0.0f;
    }
    const Track* const tracks = Load<const Track*>(handle + HandleFirstTrack);
    const Node* const nodes = Load<const Node*>(clip + ClipNodes);
    if (tracks == nullptr || nodes == nullptr) {
        return 0.0f;
    }
    return std::clamp(row.place.opacity, 0.0f, 1.0f) *
           std::clamp(nodes[tracks[ControlTrack].node].opacity, 0.0f, 1.0f);
}

// Shows where the page's rows lie among all the settings, on a bar beside them.
void ShowBar() {
    const float count = static_cast<float>(MenuSettings::ListedCount());
    const float shown = static_cast<float>(g_slots.size());
    if (g_phase == Phase::List || g_phase == Phase::Pressing || g_phase == Phase::Leaving ||
        count <= shown || !Loaded(g_slots.front())) {
        g_thumb = -1.0f;
        UiCapture::SetScrollBar({});
        g_tip_place.opacity = 0.0f;
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const float wanted = static_cast<float>(g_top) / (count - shown);
    if (g_thumb < 0.0f) {
        g_thumb = wanted;
    } else {
        const float seconds = std::chrono::duration<float>(now - g_thumb_time).count();
        g_thumb += (wanted - g_thumb) * (1.0f - std::exp(-seconds / ThumbTime));
    }
    g_thumb_time = now;
    const Node& first = g_slots.front().place;
    const Node& last = g_slots.back().place;
    const float top = PlateY(0.5f * CanvasHeight - first.world[13] * UnitPixels - BarAbove);
    const float bottom = PlateY(0.5f * CanvasHeight - last.world[13] * UnitPixels + BarBelow);
    const float thumb = std::max(MinThumb, (bottom - top) * shown / count);
    const float thumb_top = top + (bottom - top - thumb) * g_thumb;
    const float x = 0.5f * CanvasWidth + first.world[12] * UnitPixels + BarRight * PlateScale();
    const float opacity = Opacity(g_slots.front());
    UiCapture::SetScrollBar({
        .x = x,
        .width = BarWidth * PlateScale(),
        .top = top,
        .bottom = bottom,
        .thumb_top = thumb_top,
        .thumb_bottom = thumb_top + thumb,
        .opacity = opacity * (g_phase == Phase::Notice ? NoticeOpacity : 1.0f),
    });
    // The tip hides while the message about the next start, which may reach over it, is open.
    const float left = x + (0.5f * BarWidth + TipGap) * PlateScale();
    g_tip_place = {
        .left = left,
        .top = std::max(top, TipTop),
        .width = CanvasWidth - TipMargin - left,
        .opacity = g_phase == Phase::Notice ? 0.0f : opacity,
    };
}

// Whether a line may break beside the character without a space: a CJK character.
bool BreaksLine(char32_t character) {
    return (character >= 0x3000 && character <= 0x9fff) ||
           (character >= 0xf900 && character <= 0xfaff) ||
           (character >= 0xff00 && character <= 0xffef);
}

// CJK closing marks, which stay on the line of the character before them.
bool Closing(char32_t character) {
    return std::u32string_view{U"\u3001\u3002\uff0c\uff0e\uff1a\uff1b\uff1f\uff01\u30fc\uff09"
                               U"\u300d\u300f\u3011\u3015\u3009\u300b\u201d"}
               .find(character) != std::u32string_view::npos;
}

// CJK opening marks, which stay on the line of the character after them.
bool Opening(char32_t character) {
    return std::u32string_view{U"\u300c\u300e\u3010\u3014\u3008\u300a\uff08\u201c"}.find(
               character) != std::u32string_view::npos;
}

// Breaks the text's lines at width in style. Words end at spaces; each CJK character is a word,
// with the opening marks before it and the closing marks after it.
std::string Wrap(TextStyle& style, std::string_view text, float width) {
    std::string wrapped;
    std::string line;
    std::string word;
    bool spaced = false;
    const auto place = [&] {
        if (word.empty()) {
            return;
        }
        std::string longer = line.empty() ? word : line + (spaced ? " " : "") + word;
        if (!line.empty() && MeasureText(style, longer.c_str())[0] > width) {
            wrapped += line + '\n';
            longer = word;
        }
        line = std::move(longer);
        word.clear();
        spaced = false;
    };
    bool after_cjk = false;
    bool after_opening = false;
    for (size_t i = 0; i < text.size();) {
        const u8 lead = static_cast<u8>(text[i]);
        const size_t length = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        const std::string_view character = text.substr(i, length);
        i += length;
        if (character == " ") {
            place();
            spaced = !line.empty();
            after_cjk = false;
            after_opening = false;
            continue;
        }
        // Only three byte characters are CJK here.
        const char32_t code = character.size() != 3
                                  ? 0
                                  : (static_cast<char32_t>(lead & 0x0f) << 12) |
                                        ((character[1] & 0x3f) << 6) | (character[2] & 0x3f);
        const bool cjk = BreaksLine(code);
        if ((cjk || after_cjk) && !Closing(code) && !after_opening) {
            place();
        }
        word += character;
        after_cjk = cjk;
        after_opening = Opening(code);
    }
    place();
    return wrapped + line;
}

// Once per setting, as its tip first shows: wraps its text and sizes its caption to the tip's
// width.
void PrepareTip() {
    if (g_tip_place.opacity <= 0.0f || g_tips[g_cursor].heading_scale > 0.0f) {
        return;
    }
    const Setting& setting = MenuSettings::All()[g_cursor];
    TextStyle style;
    std::array<char, 0x300> buffer{};
    const std::string caption = std::string{LabelPrefix} + setting.label;
    const char* const heading = FillStyle(style, caption.c_str(), buffer);
    if (heading == nullptr) {
        return;
    }
    style.box_width = 0.0f;
    TipText& tip = g_tips[g_cursor];
    tip.heading_size = MeasureText(style, heading);
    tip.heading_scale =
        std::min(TipHeadingScale, g_tip_place.width / std::max(tip.heading_size[0], 1.0f));
    std::string body = Wrap(style, Shown(setting.tip), g_tip_place.width / TipBodyScale);
    if (setting.effects[0] != Effect::Unrated) {
        body += "\n\n" + Shown(EffectsTitle);
        for (size_t part = 0; part < EffectParts.size(); ++part) {
            body += std::string{"\n"} + EffectParts[part] + ": " +
                    Shown(EffectNames[static_cast<size_t>(setting.effects[part])]);
        }
    }
    std::scoped_lock lock{g_records_mutex};
    tip.body = std::move(body);
}

// Draws the cursor's setting's tip: its caption over its text.
void DrawTip() {
    const TipText& tip = g_tips[g_cursor];
    if (g_tip_place.opacity <= 0.0f || tip.heading_scale <= 0.0f) {
        return;
    }
    const Setting& setting = MenuSettings::All()[g_cursor];
    const auto draw = [](const std::string& key, float scale, float top) {
        TextStyle style;
        style.opacity = g_tip_place.opacity;
        style.edge_opacity = g_tip_place.opacity;
        std::array<char, 0x300> buffer{};
        const char* const text = FillStyle(style, key.c_str(), buffer);
        if (text != nullptr) {
            style.box_width = 0.0f;
            // The captions' style draws a text from its top left corner.
            QueueText(style, text, g_tip_place.left, top, scale);
        }
    };
    draw(std::string{LabelPrefix} + setting.label, tip.heading_scale, g_tip_place.top);
    draw(std::string{TipPrefix} + setting.label, TipBodyScale,
         g_tip_place.top + tip.heading_size[1] * tip.heading_scale + TipHeadingSpace);
}

void Tick(u64 system) {
    if (g_phase != Phase::List) {
        PlaceSlots(system);
    }
    const auto tick = Call<HandleFunction>(TickClip);
    if (Loaded(g_entry)) {
        tick(HandleOf(g_entry));
    }
    for (const OwnRow& slot : g_slots) {
        if (Loaded(slot)) {
            tick(HandleOf(slot));
            PlaceTexts(slot);
        }
    }
    ShowBar();
    PrepareTip();
}

u64 PS4_SYSV_ABI OnPlaceRows(u64 system) {
    if (!g_broken && Load<s32>(system + SystemLoad) == SystemClipsLoaded) {
        if (g_system != system) {
            MakeRows(system);
        }
        if (!RowsLoaded()) {
            if (++g_load_frames < LoadFrames) {
                return 0;
            }
            LOG_ERROR(Render_Vulkan, "GR2port: the Graphics Settings rows did not load");
            g_broken = true;
        }
    }
    const u64 placed = Core::Recompiled::Call(g_place_rows, system);
    if (placed != 0 && !g_broken && system == g_system && !g_entry.hung && RowsLoaded()) {
        HangEntry(system);
        PlaceSlots(system);
        HangSlots();
        PageSliders::Hang(system);
    }
    return placed;
}

void PS4_SYSV_ABI OnSystemFrame(u64 page) {
    const u64 system = Load<u64>(Game(SystemObject));
    if (g_broken || system == 0 || system != g_system || !g_entry.hung ||
        Load<u8>(page + PageActive) == 0) {
        Core::Recompiled::Call(g_system_frame, page);
        return;
    }
    const u64 input = Load<u64>(Load<u64>(Game(PauseMenu)) + PauseMenuInput);
    if (Run(page, system, input)) {
        const u8 enabled = Load<u8>(input + InputEnabled);
        Store<u8>(input + InputEnabled, 0);
        Core::Recompiled::Call(g_system_frame, page);
        Store<u8>(input + InputEnabled, enabled);
    } else {
        Core::Recompiled::Call(g_system_frame, page);
    }
    Tick(system);
}

void PS4_SYSV_ABI OnEndSystem(u64 system) {
    if (system == g_system) {
        End(g_entry);
        for (OwnRow& slot : g_slots) {
            End(slot);
        }
        PageSliders::End(system);
        g_system = 0;
        g_phase = Phase::List;
        g_thumb = -1.0f;
        UiCapture::SetScrollBar({});
    }
    Core::Recompiled::Call(g_end_system, system);
}

} // namespace

bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    SetBase(module_base);
    g_started = Settings::Get();
    g_plate_scale = static_cast<float>(CanvasWidth) / CanvasHeight / GamePatches::AspectRatio();
    // The hooks go in all together or not at all.
    const std::array entries{PlaceRows, SystemFrame, SlideRows, EndSystem};
    if (capacity - c.getSize() < entries.size() * Hooks::MaxStubBytes ||
        !std::ranges::all_of(
            entries, [&](const Hooks::Entry& entry) { return Hooks::Holds(module_base, entry); }) ||
        !Hooks::Replace(module_base, PlaceRows, c, capacity, &OnPlaceRows, g_place_rows) ||
        !Hooks::Replace(module_base, SystemFrame, c, capacity, &OnSystemFrame, g_system_frame) ||
        !Hooks::Replace(module_base, SlideRows, c, capacity, &OnSlideRows, g_slide_rows) ||
        !Hooks::Replace(module_base, EndSystem, c, capacity, &OnEndSystem, g_end_system)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the System Menu is not the expected code");
        return false;
    }
    PageSliders::Install(module_base, c, capacity);
    LOG_INFO(Render_Vulkan, "GR2port: the System Menu has a Graphics Settings row");
    return true;
}

u64 FindText(u64 texts, const char* key, MenuKit::FindTextFunction find) {
    const std::string_view name{key};
    std::scoped_lock lock{g_records_mutex};
    if (const auto found = g_records.find(name); found != g_records.end()) {
        return reinterpret_cast<u64>(found->second.data());
    }
    const char* model = nullptr;
    std::string_view english;
    bool shown = true;
    if (name == EntryKey) {
        model = "ui_system_menu_1_1_6";
        english = Title;
    } else if (name == EntrySelectedKey) {
        model = "ui_system_menu_2_1_6";
        english = Title;
    } else if (name == HeaderKey) {
        model = "ui_system_menu_header_2_6";
        english = Title;
    } else if (name == NoticeKey) {
        model = "ui_menu_yesno_system_1";
        english = Notice;
    } else if (name.starts_with(BlankPrefix)) {
        const std::string_view slot = name.substr(BlankPrefix.size());
        model = slot == "1"   ? "ui_system_menu_1_6_4"
                : slot == "2" ? "ui_system_menu_2_6_4"
                              : "ui_system_menu_3_4_1";
    } else if (name.starts_with(TipPrefix)) {
        // The tip's text is in the shown language already, and shows once PrepareTip made it.
        const std::string_view label = name.substr(TipPrefix.size());
        const std::span<const Setting> settings = MenuSettings::All();
        const auto setting = std::ranges::find_if(
            settings, [&](const Setting& candidate) { return label == candidate.label; });
        if (setting == settings.end() || g_tips[setting - settings.begin()].body.empty()) {
            return 0;
        }
        model = "ui_system_menu_3_4_1";
        english = g_tips[setting - settings.begin()].body;
        shown = false;
    } else if (name.starts_with(LabelPrefix)) {
        model = "ui_system_menu_3_4_1";
        english = name.substr(LabelPrefix.size());
    } else if (name.starts_with(SelectedValuePrefix)) {
        model = "ui_system_menu_1_6_4";
        english = name.substr(SelectedValuePrefix.size());
    } else if (name.starts_with(PlainValuePrefix)) {
        model = "ui_system_menu_2_6_4";
        english = name.substr(PlainValuePrefix.size());
    } else if (name.starts_with(PageSliders::KeyPrefix)) {
        model = PageSliders::ModelKey;
        english = name.substr(PageSliders::KeyPrefix.size());
    } else {
        return 0;
    }
    const u64 record = Core::Recompiled::Call(find, texts, model);
    if (record == 0) {
        return 0;
    }
    const auto made = g_records.emplace(
        std::string{name}, MakeRecord(record, shown ? Shown(english) : std::string{english}));
    return reinterpret_cast<u64>(made.first->second.data());
}

void AfterDrawClip(u64 handle, u64 context, MenuKit::DrawFunction draw) {
    const u64 system = g_system;
    if (system == 0 || g_broken || Load<u64>(Game(SystemObject)) != system) {
        return;
    }
    const u64 rows = Load<u64>(system + SystemRows);
    const u64 first = rows != 0 ? Load<u64>(rows) : 0;
    if (first == 0 || handle != Load<u64>(first + RowHandle)) {
        return;
    }
    const s32 category = Load<s32>(system + SystemCategory);
    if (category == MenuCategory && g_entry.hung) {
        Core::Recompiled::Call(draw, HandleOf(g_entry), context);
    } else if (category == PageCategory && g_phase != Phase::List) {
        for (const OwnRow& slot : g_slots) {
            if (slot.hung) {
                Core::Recompiled::Call(draw, HandleOf(slot), context);
            }
        }
        DrawTip();
    }
    PageSliders::Draw(system, context, draw);
}

} // namespace Gr2Port::GraphicsMenu
