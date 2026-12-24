// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/low_energy_alert.h"
#include "graphics/gr2port/menu_kit.h"
#include "graphics/gr2port/page_sliders.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/slide_motion.h"
#include "graphics/gr2port/special_cameras.h"
#include "graphics/gr2port/ui_capture.h"

namespace Gr2Port::PageSliders {

namespace {

using namespace MenuKit;

// void FUN_01313390(slider): finishes a slider once its clip loaded.
constexpr VAddr SliderLoaded = 0x1313390;
// void FUN_01313650(slider): ends a slider's clip handle and frees its node list; the slider
// stays.
constexpr VAddr EndSlider = 0x1313650;
constexpr u32 CanvasWidth = 1920;
constexpr u32 CanvasHeight = 1080;
// The object every System page shares, and the category it shows.
constexpr VAddr SystemObject = 0x1eee210;
constexpr u64 SystemCategory = 0x10c;
// The game's names: the slider clip and its caption's text slot.
constexpr VAddr SliderAsset = 0x18f4970;
constexpr VAddr Text01 = 0x18f7194;
// The class of a System Menu slider.
constexpr VAddr SliderClass = 0x1ae8370;

// A page's state: it enters, slides in, takes input, plays the press of Reset to Defaults, slides
// out.
constexpr u64 PageState = 0x08;
constexpr s32 PageEnter = 0;
constexpr s32 PageInput = 2;
constexpr s32 PageReset = 3;
constexpr s32 PageClosing = 4;

// A menu's input: the frames between the repeats of a held button. A slider's button held for
// FastRepeats frames steps by FastStep and repeats every FastFrames frames.
constexpr u64 InputRepeatFrames = 0x84;
constexpr u32 FastFrames = 2;
constexpr u32 FastRepeats = 10;
constexpr s32 FastStep = 2;

// A System Menu row: its class and its kind. The class has the row's frame, its show, its select
// and its selected test in these slots.
constexpr u64 RowKind = 0x08;
constexpr u64 TickSlot = 0x10;
constexpr u64 ShowSlot = 0x28;
constexpr u64 SelectSlot = 0x30;
constexpr u64 SelectedSlot = 0x38;
constexpr s32 SliderKind = 2;
// A slider: its value from 0 to 100 with 50 for the game's own, its lowest and its highest value.
constexpr size_t SliderBytes = 0x50;
constexpr u64 SliderValue = 0x3c;
constexpr u64 SliderLow = 0x44;
constexpr u64 SliderHigh = 0x48;
constexpr s32 SliderLoading = 1;
constexpr s32 SliderTop = 100;
constexpr s32 SliderDefault = 50;
constexpr float CaptionWidth = 580.0f;
// A clip's text bindings.
constexpr u64 ClipBindings = 0x08;
// A load request: its references, its callback and the callback's argument.
constexpr u64 RequestBytes = 0x18;
constexpr u64 RequestCallback = 0x08;
constexpr u64 RequestArgument = 0x10;
// A slider's slides, as FUN_01310660 plays them. Track 0 moves the slider, and its animation 3
// gives the selected look; track 1 moves the knob.
constexpr size_t SlideTrack = 0;
constexpr size_t KnobTrack = 1;
constexpr size_t InAnimation = 0;
constexpr size_t OutAnimation = 1;
constexpr size_t SelectedAnimation = 3;

constexpr u32 DownSound = 0x33f3f50e;
constexpr u32 UpSound = 0xda16c583;

// An added row: its caption, its setting, and how much of the setting one step of a slider is. A
// step of 0 makes the row a switch, Off at 0 and On at 1.
struct Added {
    const char* caption;
    u32 (*get)(const Settings::Values& values);
    void (*set)(Settings::Values& values, u32 amount);
    u32 step;

    constexpr bool IsSwitch() const {
        return step == 0;
    }
};
// The most sliders a page has of its own, the most rows it takes, and the most rows of a page.
constexpr size_t MostOwn = 3;
constexpr size_t MostAdded = 3;
constexpr size_t MostRows = 7;
// The settings of a page's added rows.
using Amounts = std::array<u32, MostAdded>;

// A page that takes rows: it lists them above or below its own sliders, in the places of those.
struct Page {
    // void (page): the page's frame.
    Hooks::Entry frame;
    // The category the System object shows on the page, where the object holds the page's rows,
    // and how many there are.
    s32 category;
    u64 rows;
    size_t row_count;
    // The rows of the page's own sliders, from the top.
    std::span<const size_t> own;
    std::span<const Added> added;
    bool added_above;
    // The rows the cursor comes onto the list from: by Down onto its top, by Up onto its bottom.
    // Off an added row at that end of the list, the cursor goes to the first of them.
    std::span<const size_t> above;
    std::span<const size_t> below;
    // Puts the settings of the added rows to use.
    void (*apply)(const Amounts& amounts);
    const char* name;
};

// FUN_01307eb0, the Camera Configuration page. Its rows: two pairs of buttons, Reset to Defaults,
// then the sliders Motion Sensitivity and Camera Sensitivity, which stand above Reset to Defaults.
// The added sliders hold the camera sensitivities in percent of the game's own.
constexpr std::array<size_t, 2> CameraSliders{5, 6};
constexpr std::array<size_t, 2> CameraAbove{2, 3};
constexpr std::array<size_t, 1> CameraBelow{4};
constexpr std::array<Added, 3> CameraAdded{{
    {"Gravity Slide Motion Steering",
     [](const Settings::Values& values) { return values.mouse.slide_motion ? 1u : 0u; },
     [](Settings::Values& values, u32 amount) { values.mouse.slide_motion = amount != 0; }, 0},
    {"Special Attack Camera Sensitivity",
     [](const Settings::Values& values) { return values.mouse.special_attack_camera; },
     [](Settings::Values& values, u32 amount) { values.mouse.special_attack_camera = amount; }, 2},
    {"Panther Mode Camera Sensitivity",
     [](const Settings::Values& values) { return values.mouse.panther_camera; },
     [](Settings::Values& values, u32 amount) { values.mouse.panther_camera = amount; }, 2},
}};
constexpr Page CameraPage{
    .frame = {0x1307eb0, 6, Hooks::FramePrologue},
    .category = 3,
    .rows = 0x90,
    .row_count = 7,
    .own = CameraSliders,
    .added = CameraAdded,
    .added_above = false,
    .above = CameraAbove,
    .below = CameraBelow,
    .apply =
        [](const Amounts& amounts) {
            SlideMotion::Set(amounts[0] != 0);
            SpecialCameras::Set(amounts[1], amounts[2]);
        },
    .name = "Camera Configuration",
};

// FUN_01313d60, the Sound page. Its rows: the sliders Music Volume and SFX Volume, Reset to
// Defaults, two buttons, then the slider Controller Speaker Volume. The sliders stand above the
// buttons, and Reset to Defaults is lowest, where Up from the highest row goes.
constexpr std::array<size_t, 3> SoundSliders{0, 1, 5};
constexpr std::array<size_t, 1> SoundAbove{2};
constexpr std::array<size_t, 2> SoundBelow{3, 4};
constexpr std::array<Added, 1> SoundAdded{{
    {"Low Energy Alert",
     [](const Settings::Values& values) { return values.game.low_energy_alert; },
     [](Settings::Values& values, u32 amount) { values.game.low_energy_alert = amount; }, 1},
}};
constexpr Page SoundPage{
    .frame = {0x1313d60, 6, Hooks::FramePrologue},
    .category = 4,
    .rows = 0xb0,
    .row_count = 6,
    .own = SoundSliders,
    .added = SoundAdded,
    .added_above = true,
    .above = SoundAbove,
    .below = SoundBelow,
    .apply = [](const Amounts& amounts) { LowEnergyAlert::Set(amounts[0]); },
    .name = "Sound",
};

// A layout unit is 100 canvas pixels, from the canvas's middle, with y upwards. The scroll bar
// stands BarRight canvas pixels right of the sliders' middle, from BarAbove above the first place
// to BarBelow below the last. Its thumb follows the list in ThumbTime.
constexpr float UnitPixels = 100.0f;
constexpr float BarRight = 330.0f;
constexpr float BarWidth = 10.0f;
constexpr float BarAbove = 72.0f;
constexpr float BarBelow = 24.0f;
constexpr float ThumbTime = 0.06f;

// One more row: its object, which the game reads and writes as one of its own, and the keys of its
// texts, which the game reads until the row loaded.
struct Row {
    alignas(32) std::array<u8, SliderBytes> object{};
    std::array<std::string, 3> keys;
    bool made = false;
};
static_assert(ButtonRowBytes <= SliderBytes);

// An added row's rows: a slider, or a switch's button rows for Off and On, of which the list has
// the one that is set.
struct AddedRow {
    std::array<Row, 2> rows;
    bool on = false;

    u64 Listed() const {
        return reinterpret_cast<u64>(rows[on ? 1 : 0].object.data());
    }
};

using HandleFunction = void PS4_SYSV_ABI (*)(u64 handle);
using BindFunction = void PS4_SYSV_ABI (*)(u64 bindings, const char* slot, const char* key);
using WidthFunction = void PS4_SYSV_ABI (*)(float width, u64 bindings, const char* key);
using LoadFunction = void PS4_SYSV_ABI (*)(u64 request, u64 clip, const char* asset,
                                           const char* name);
using RowFlagFunction = void PS4_SYSV_ABI (*)(u64 row, u8 flag);
using RowTestFunction = u8 PS4_SYSV_ABI (*)(u64 row);
using CanvasFunction = void PS4_SYSV_ABI (*)(u64 clip, u64 canvas, u32 zero, u32 width, u32 height);
using PageFunction = void PS4_SYSV_ABI (*)(u64 page);
using AlignFunction = s32 PS4_SYSV_ABI (*)(u64 heap, u64* block, u64 alignment, u64 size);
using FreeFunction = void PS4_SYSV_ABI (*)(u64 heap, u64 block);

// A page and its list of rows.
struct Listing {
    const Page* page;
    // The page's own frame, once it is hooked.
    PageFunction frame = nullptr;
    std::array<AddedRow, MostAdded> added;
    // Once the rows hang on the page: the page's rows, the listed ones and the places of the
    // page's own sliders.
    std::array<u64, MostRows> rows{};
    std::array<u64, MostOwn + MostAdded> list{};
    std::array<u64, MostOwn> places{};
    // The first listed row on screen.
    int top = 0;
    // Where the scroll bar's thumb is, from 0 at the top to 1 at the bottom, or -1 until the page
    // shows it, and when it last moved.
    float thumb = -1.0f;
    std::chrono::steady_clock::time_point thumb_time;
    // The frames Right and Left were held, up to FastRepeats.
    u32 right = 0;
    u32 left = 0;
    // The settings as the page opened.
    Amounts opened{};
    std::atomic<u64> saves{0};

    int OnScreen() const {
        return static_cast<int>(page->own.size());
    }
    int Listed() const {
        return static_cast<int>(page->own.size() + page->added.size());
    }
    bool IsAdded(int index) const {
        return page->added_above ? index < static_cast<int>(page->added.size())
                                 : index >= OnScreen();
    }
    // The place in the list of the page's first added row.
    int FirstAdded() const {
        return page->added_above ? 0 : OnScreen();
    }
    std::vector<Row*> Made() {
        std::vector<Row*> made;
        for (AddedRow& row : added) {
            for (Row& each : row.rows) {
                if (each.made) {
                    made.push_back(&each);
                }
            }
        }
        return made;
    }
};
static_assert(CameraPage.own.size() <= MostOwn && CameraPage.added.size() <= MostAdded &&
              CameraPage.row_count <= MostRows);
static_assert(SoundPage.own.size() <= MostOwn && SoundPage.added.size() <= MostAdded &&
              SoundPage.row_count <= MostRows);

std::array<Listing, 2> g_listings{{{&CameraPage}, {&SoundPage}}};
// The System object the rows belong to, and whether they hang on its pages.
u64 g_system = 0;
bool g_hung = false;
// A row never loaded: it keeps its memory, and the pages stay as the game made them.
bool g_broken = false;

VAddr Object(const Row& row) {
    return reinterpret_cast<VAddr>(row.object.data());
}

bool Loaded(const Row* row) {
    return Load<s32>(Object(*row) + RowLoad) == RowReady;
}

bool IsSlider(u64 row) {
    return Load<s32>(row + RowKind) == SliderKind;
}

u64 ClipOf(u64 row) {
    const u64 handle = Load<u64>(row + RowHandle);
    return handle != 0 ? Load<u64>(handle + HandleClip) : 0;
}

template <typename Function>
GameFunction<Function> Method(u64 row, u64 slot) {
    return {reinterpret_cast<Function>(Load<u64>(Load<u64>(row) + slot))};
}

void Show(u64 row, bool shown) {
    Method<RowFlagFunction>(row, ShowSlot)(row, shown ? 1 : 0);
}

void Select(u64 row, bool selected) {
    Method<RowFlagFunction>(row, SelectSlot)(row, selected ? 1 : 0);
}

bool Selected(u64 row) {
    return Method<RowTestFunction>(row, SelectedSlot)(row) != 0;
}

Amounts AmountsOf(const Listing& listing) {
    Amounts amounts{};
    for (size_t i = 0; i < listing.page->added.size(); ++i) {
        const Added& added = listing.page->added[i];
        const AddedRow& row = listing.added[i];
        amounts[i] = added.IsSwitch()
                         ? u32{row.on}
                         : static_cast<u32>(Load<s32>(row.Listed() + SliderValue)) * added.step;
    }
    return amounts;
}

void Apply(const Listing& listing) {
    listing.page->apply(AmountsOf(listing));
}

// Writes a page's settings to config.json on a thread of its own. Only the latest save writes.
void Save(Listing& listing, const Amounts& amounts) {
    const u64 number = listing.saves.fetch_add(1) + 1;
    std::thread([&listing, amounts, number] {
        if (listing.saves.load() != number) {
            return;
        }
        if (Settings::Update([&](Settings::Values& stored) {
                for (size_t i = 0; i < listing.page->added.size(); ++i) {
                    listing.page->added[i].set(stored, amounts[i]);
                }
            })) {
            LOG_INFO(Render_Vulkan, "GR2port: the settings of the {} page's rows are saved",
                     listing.page->name);
        }
    }).detach();
}

// Makes a slider as the System Menu makes its own, at value.
bool MakeSlider(Row& slider, const char* caption, s32 value) {
    const VAddr object = Object(slider);
    slider.object = {};
    slider.keys[0] = std::string{KeyPrefix} + caption;
    const u64 heap = Load<u64>(Game(Heap));
    u64 request = 0;
    if (Call<AlignFunction>(HeapAlign)(heap, &request, 0x20, RequestBytes) != 0 || request == 0) {
        return false;
    }
    Store<s32>(request, 1);
    Store<u64>(request + RequestCallback, 0);
    Store<u64>(request + RequestArgument, 0);
    Store<u64>(object, Game(SliderClass));
    Store<s32>(object + RowKind, SliderKind);
    Store<s32>(object + SliderHigh, SliderTop);
    Store<s32>(object + SliderValue, value);
    Call<HandleFunction>(MakeHandle)(object + RowHandle);
    const u64 clip = ClipOf(object);
    if (clip == 0) {
        Call<FreeFunction>(HeapFree)(heap, request);
        return false;
    }
    const u64 bindings = clip + ClipBindings;
    Call<BindFunction>(BindText)(bindings, reinterpret_cast<const char*>(Game(Text01)),
                                 slider.keys[0].c_str());
    Call<WidthFunction>(BindWidth)(CaptionWidth, bindings, slider.keys[0].c_str());
    const char* const asset = reinterpret_cast<const char*>(Game(SliderAsset));
    Call<LoadFunction>(LoadClip)(request, clip, asset, asset);
    Store<s32>(object + RowLoad, SliderLoading);
    Store<u64>(request + RequestCallback, Game(SliderLoaded));
    Store<u64>(request + RequestArgument, object);
    // The last reference to the request runs its callback and frees it.
    if (std::atomic_ref<s32>{*reinterpret_cast<s32*>(request)}.fetch_sub(1) == 1) {
        Call<RowFunction>(SliderLoaded)(object);
        Call<FreeFunction>(HeapFree)(heap, request);
    }
    slider.made = true;
    return true;
}

// Makes an added row at the setting's amount.
bool Make(AddedRow& row, const Added& added, u32 amount) {
    if (!added.IsSwitch()) {
        return MakeSlider(row.rows[0], added.caption, static_cast<s32>(amount / added.step));
    }
    row.on = amount != 0;
    constexpr std::array<std::string_view, 2> states{"Off", "On"};
    for (size_t i = 0; i < states.size(); ++i) {
        Row& state = row.rows[i];
        state.object = {};
        state.keys = {std::string{SelectedValuePrefix}.append(states[i]),
                      std::string{PlainValuePrefix}.append(states[i]),
                      std::string{LabelPrefix} + added.caption};
        state.made = MakeButtonRow(Object(state), state.keys, 0.0f);
        if (!state.made) {
            return false;
        }
    }
    return true;
}

void HangFrom(u64 row, u64 place) {
    const u64 clip = ClipOf(row);
    if (Load<u64>(clip + ClipParent) == place) {
        return;
    }
    Store<u64>(clip + ClipParent, place);
    Call<CanvasFunction>(SetCanvas)(clip, Game(Canvas), 0, CanvasWidth, CanvasHeight);
}

// Hangs the listed rows from the first one on screen in the page's places, and hides the others.
void ShowList(const Listing& listing) {
    for (int i = 0; i < listing.Listed(); ++i) {
        const bool on_screen = i >= listing.top && i < listing.top + listing.OnScreen();
        if (on_screen) {
            HangFrom(listing.list[i], listing.places[i - listing.top]);
        }
        Show(listing.list[i], on_screen);
    }
}

// The listed row the cursor is on, or the number of listed rows.
int Cursor(const Listing& listing) {
    for (int i = listing.top; i < listing.top + listing.OnScreen(); ++i) {
        if (Selected(listing.list[i])) {
            return i;
        }
    }
    return listing.Listed();
}

void Move(Listing& listing, int from, int to) {
    Select(listing.list[from], false);
    const int top = std::clamp(listing.top, to - listing.OnScreen() + 1, to);
    if (top != listing.top) {
        listing.top = top;
        ShowList(listing);
    }
    Select(listing.list[to], true);
    Sound(to > from ? DownSound : UpSound);
}

// Sets a switch, and with it which of its rows the list has.
void Turn(Listing& listing, size_t index, bool on) {
    AddedRow& row = listing.added[index];
    if (row.on == on) {
        return;
    }
    const u64 from = row.Listed();
    row.on = on;
    const u64 to = row.Listed();
    listing.list[listing.FirstAdded() + index] = to;
    Select(to, Selected(from));
    Select(from, false);
    Show(from, false);
    ShowList(listing);
}

// Steps an added slider's value as the page steps its own: by 1, by FastStep once its button was
// held for FastRepeats frames, and around to the other end on a fresh press at an end.
void Step(const Listing& listing, u64 slider, s32 sign, u32 held) {
    const s32 value = Load<s32>(slider + SliderValue);
    const s32 low = Load<s32>(slider + SliderLow);
    const s32 high = Load<s32>(slider + SliderHigh);
    const s32 next =
        held < 2 && value == (sign > 0 ? high : low)
            ? (sign > 0 ? low : high)
            : std::clamp(value + sign * (held >= FastRepeats ? FastStep : 1), low, high);
    if (next == value) {
        return;
    }
    Store<s32>(slider + SliderValue, next);
    Apply(listing);
    Sound(sign > 0 ? UpSound : DownSound);
}

// The cursor comes onto an end of the list, the listed row to, from one of the rows from. The
// page moves it onto a slider of its own; true when it went onto an added one here.
bool Enter(Listing& listing, int to, std::span<const size_t> from, u32 sound) {
    const int top = to == 0 ? 0 : listing.Listed() - listing.OnScreen();
    if (top != listing.top) {
        listing.top = top;
        ShowList(listing);
    }
    if (!listing.IsAdded(to)) {
        return false;
    }
    for (const size_t row : from) {
        if (Selected(listing.rows[row])) {
            Select(listing.rows[row], false);
        }
    }
    Select(listing.list[to], true);
    Sound(sound);
    return true;
}

// The cursor goes off the added row at, an end of the list, to row.
void Leave(const Listing& listing, int at, size_t row, u32 sound) {
    Select(listing.list[at], false);
    Select(listing.rows[row], true);
    Sound(sound);
}

// Moves the cursor through the list and changes the added rows ahead of the page's own input code,
// in its order of Down, Left, Up and Right. True when the page must not see this input.
bool Steer(Listing& listing, u64 input) {
    if (Load<u8>(input + InputEnabled) == 0) {
        return false;
    }
    const u32 pressed = Load<u32>(input + InputPressed);
    const u32 held = Load<u32>(input + InputHeld);
    const u32 repeated = Load<u32>(input + InputRepeated);
    const bool horizontal = (held & LeftButtons) == 0 || (held & RightButtons) == 0;
    if (horizontal) {
        listing.right = (held & RightButtons) != 0 ? std::min(listing.right + 1, FastRepeats) : 0;
        listing.left = (held & LeftButtons) != 0 ? std::min(listing.left + 1, FastRepeats) : 0;
    }
    const int last = listing.Listed() - 1;
    const int at = Cursor(listing);
    const bool on_switch = at <= last && listing.IsAdded(at) && !IsSlider(listing.list[at]);
    const auto flip = [&listing, at] {
        const size_t index = at - listing.FirstAdded();
        const bool on = !listing.added[index].on;
        Turn(listing, index, on);
        Apply(listing);
        Sound(on ? UpSound : DownSound);
    };
    if ((pressed & (OptionsButton | ButtonBit(CancelButton))) != 0) {
        return false;
    }
    if ((pressed & ButtonBit(DecideButton)) != 0) {
        if (on_switch) {
            flip();
        }
        return on_switch;
    }
    const bool vertical = (held & UpButtons) == 0 || (held & DownButtons) == 0;
    const bool down = vertical && (repeated & DownButtons) != 0;
    const bool up = vertical && (repeated & UpButtons) != 0;
    const bool left = horizontal && (repeated & LeftButtons) != 0;
    const bool right = horizontal && (repeated & RightButtons) != 0;
    const Page& page = *listing.page;
    const auto selected = [&listing](size_t row) { return Selected(listing.rows[row]); };
    if (at > last) {
        if (down && std::ranges::any_of(page.above, selected)) {
            return Enter(listing, 0, page.above, DownSound);
        }
        if (!down && up && std::ranges::any_of(page.below, selected)) {
            return Enter(listing, last, page.below, UpSound);
        }
        return false;
    }
    if (down) {
        if (at < last) {
            Move(listing, at, at + 1);
        } else if (listing.IsAdded(at)) {
            Leave(listing, at, page.below.front(), DownSound);
        } else {
            return false;
        }
        return true;
    }
    if (!listing.IsAdded(at)) {
        // The page steps its own sliders and moves the cursor up off the first listed.
        if (!left && up && at > 0) {
            Move(listing, at, at - 1);
            return true;
        }
        return false;
    }
    if (on_switch && (left || right)) {
        // A held button flips the switch once.
        if (std::max(listing.left, listing.right) < 2) {
            flip();
        }
    } else if (left) {
        Step(listing, listing.list[at], -1, listing.left);
    } else if (up && at > 0) {
        Move(listing, at, at - 1);
    } else if (up) {
        Leave(listing, at, page.above.front(), UpSound);
    } else if (right) {
        Step(listing, listing.list[at], 1, listing.right);
    }
    return true;
}

void Open(Listing& listing) {
    for (const Row* const row : listing.Made()) {
        if (Selected(Object(*row))) {
            Select(Object(*row), false);
        }
    }
    listing.top = 0;
    ShowList(listing);
    listing.thumb = -1.0f;
    listing.right = 0;
    listing.left = 0;
    listing.opened = AmountsOf(listing);
}

// Shows the scroll bar beside the list. It hides on other categories: the System Menu's list
// hangs from the same places and fades them in again as the page goes.
void ShowBar(Listing& listing) {
    const Node& first = *reinterpret_cast<const Node*>(listing.places.front());
    const Node& last = *reinterpret_cast<const Node*>(listing.places[listing.OnScreen() - 1]);
    const auto now = std::chrono::steady_clock::now();
    const float wanted =
        static_cast<float>(listing.top) / static_cast<float>(listing.Listed() - listing.OnScreen());
    if (listing.thumb < 0.0f) {
        listing.thumb = wanted;
    } else {
        const float seconds = std::chrono::duration<float>(now - listing.thumb_time).count();
        listing.thumb += (wanted - listing.thumb) * (1.0f - std::exp(-seconds / ThumbTime));
    }
    listing.thumb_time = now;
    const float top = 0.5f * CanvasHeight - first.world[13] * UnitPixels - BarAbove;
    const float bottom = 0.5f * CanvasHeight - last.world[13] * UnitPixels + BarBelow;
    const float thumb = (bottom - top) * listing.OnScreen() / listing.Listed();
    const float thumb_top = top + (bottom - top - thumb) * listing.thumb;
    UiCapture::SetScrollBar({
        .x = 0.5f * CanvasWidth + first.world[12] * UnitPixels + BarRight,
        .width = BarWidth,
        .top = top,
        .bottom = bottom,
        .thumb_top = thumb_top,
        .thumb_bottom = thumb_top + thumb,
        .opacity = Load<s32>(g_system + SystemCategory) == listing.page->category
                       ? std::clamp(first.opacity, 0.0f, 1.0f)
                       : 0.0f,
    });
}

void OnPage(Listing& listing, u64 page) {
    if (!g_hung || Load<u64>(Game(SystemObject)) != g_system) {
        Core::Recompiled::Call(listing.frame, page);
        return;
    }
    const u64 input = Load<u64>(Load<u64>(Game(PauseMenu)) + PauseMenuInput);
    const s32 state = Load<s32>(page + PageState);
    if (state == PageEnter) {
        Open(listing);
    }
    if (state == PageInput && Steer(listing, input)) {
        const u8 enabled = Load<u8>(input + InputEnabled);
        Store<u8>(input + InputEnabled, 0);
        Core::Recompiled::Call(listing.frame, page);
        Store<u8>(input + InputEnabled, enabled);
        // The page's input code sets the repeats' pace from its own counts.
        if (std::max(listing.right, listing.left) >= FastRepeats) {
            Store<u32>(input + InputRepeatFrames, FastFrames);
        }
    } else {
        Core::Recompiled::Call(listing.frame, page);
    }
    const s32 next = Load<s32>(page + PageState);
    if (state == PageInput && next == PageReset) {
        for (size_t i = 0; i < listing.page->added.size(); ++i) {
            if (listing.page->added[i].IsSwitch()) {
                Turn(listing, i, false);
            } else {
                Store<s32>(listing.added[i].Listed() + SliderValue, SliderDefault);
            }
        }
        Apply(listing);
    } else if (state == PageInput && next == PageClosing) {
        if (const Amounts amounts = AmountsOf(listing); amounts != listing.opened) {
            Save(listing, amounts);
        }
    }
    for (const Row* const row : listing.Made()) {
        Method<RowFunction>(Object(*row), TickSlot)(Object(*row));
    }
    ShowBar(listing);
}

void PS4_SYSV_ABI OnCameraPage(u64 page) {
    OnPage(g_listings[0], page);
}

void PS4_SYSV_ABI OnSoundPage(u64 page) {
    OnPage(g_listings[1], page);
}

// The listing of the page that system shows, once the rows hang on it, or null.
Listing* Shown(u64 system) {
    if (system != g_system || !g_hung) {
        return nullptr;
    }
    const s32 category = Load<s32>(system + SystemCategory);
    const auto shown = std::ranges::find_if(g_listings, [category](const Listing& listing) {
        return listing.frame != nullptr && listing.page->category == category;
    });
    return shown != g_listings.end() ? &*shown : nullptr;
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    constexpr std::array<PageFunction, 2> frames{&OnCameraPage, &OnSoundPage};
    for (size_t i = 0; i < g_listings.size(); ++i) {
        Listing& listing = g_listings[i];
        if (capacity - c.getSize() < Hooks::MaxStubBytes ||
            !Hooks::Holds(module_base, listing.page->frame) ||
            !Hooks::Replace(module_base, listing.page->frame, c, capacity, frames[i],
                            listing.frame)) {
            LOG_ERROR(Render_Vulkan, "GR2port: the {} page is not the expected code",
                      listing.page->name);
        }
    }
}

void MakeRows(u64 system) {
    if (g_broken) {
        return;
    }
    const Settings::Values values = Settings::Get();
    bool made = false;
    for (Listing& listing : g_listings) {
        if (listing.frame == nullptr) {
            continue;
        }
        for (size_t i = 0; i < listing.page->added.size(); ++i) {
            const Added& added = listing.page->added[i];
            if (!Make(listing.added[i], added, added.get(values))) {
                LOG_ERROR(Render_Vulkan, "GR2port: the {} page's rows could not be made",
                          listing.page->name);
                g_broken = true;
                return;
            }
        }
        made = true;
    }
    if (made) {
        g_system = system;
    }
}

bool RowsLoaded() {
    return g_system == 0 || g_broken || std::ranges::all_of(g_listings, [](Listing& listing) {
               return std::ranges::all_of(listing.Made(), &Loaded);
           });
}

void Hang(u64 system) {
    if (system != g_system || g_broken || g_hung) {
        return;
    }
    for (Listing& listing : g_listings) {
        if (listing.frame == nullptr) {
            continue;
        }
        const Page& page = *listing.page;
        const u64 rows = Load<u64>(system + page.rows);
        for (size_t i = 0; i < page.row_count; ++i) {
            listing.rows[i] = Load<u64>(rows + i * sizeof(u64));
        }
        size_t listed = page.added_above ? page.added.size() : 0;
        for (size_t i = 0; i < page.own.size(); ++i) {
            const u64 row = listing.rows[page.own[i]];
            listing.list[listed++] = row;
            listing.places[i] = Load<u64>(ClipOf(row) + ClipParent);
        }
        listed = page.added_above ? 0 : listed;
        for (size_t i = 0; i < page.added.size(); ++i) {
            listing.list[listed++] = listing.added[i].Listed();
        }
        for (const Row* const row : listing.Made()) {
            HangFrom(Object(*row), listing.places[page.own.size() - 1]);
            Show(Object(*row), false);
        }
        listing.top = 0;
    }
    g_hung = true;
}

void BeforeSlide(u64 system, u32 mode) {
    Listing* const listing = Shown(system);
    if (listing == nullptr || mode != SlideIn) {
        return;
    }
    // The page showed every row of its own and put the cursor on its first.
    ShowList(*listing);
    if (!listing->IsAdded(0)) {
        return;
    }
    for (const size_t own : listing->page->own) {
        if (Selected(listing->rows[own])) {
            Select(listing->rows[own], false);
        }
    }
    Select(listing->list[0], true);
}

void Slide(u64 system, u32 mode) {
    Listing* const listing = Shown(system);
    if (listing == nullptr || (mode != SlideIn && mode != SlideOut)) {
        return;
    }
    for (const Row* const made : listing->Made()) {
        const u64 row = Object(*made);
        const u64 handle = Load<u64>(row + RowHandle);
        if (!IsSlider(row)) {
            Call<RowModeFunction>(AnimateRow)(row, mode);
        } else if (mode == SlideIn) {
            PlayTrack(handle, SlideTrack, Selected(row) ? SelectedAnimation : InAnimation);
            PlayTrack(handle, KnobTrack, InAnimation);
        } else {
            PlayTrack(handle, SlideTrack, OutAnimation);
            PlayTrack(handle, KnobTrack, OutAnimation);
        }
    }
}

void Draw(u64 system, u64 context, MenuKit::DrawFunction draw) {
    Listing* const listing = Shown(system);
    if (listing == nullptr) {
        return;
    }
    for (const Row* const row : listing->Made()) {
        Core::Recompiled::Call(draw, Load<u64>(Object(*row) + RowHandle), context);
    }
}

void End(u64 system) {
    if (system != g_system || g_system == 0) {
        return;
    }
    for (Listing& listing : g_listings) {
        for (Row* const row : listing.Made()) {
            if (!Loaded(row)) {
                g_broken = true;
                continue;
            }
            const u64 object = Object(*row);
            Call<RowFunction>(IsSlider(object) ? EndSlider : EndRow)(object);
            row->made = false;
        }
    }
    g_hung = false;
    g_system = 0;
}

} // namespace Gr2Port::PageSliders
