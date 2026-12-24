// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common/types.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/game_memory.h"

// What GR2port's rows in the game's menus share: the game's code and data by GoldHEN address, the
// pad input its menus read, its clips, text records, sounds and dialog.
namespace Gr2Port::MenuKit {

// The pause menu, which holds the input its pages read.
constexpr VAddr PauseMenu = 0x1eee178;
constexpr u64 PauseMenuInput = 0xd0;
// The bit numbers of the buttons that decide and cancel.
constexpr VAddr DecideButton = 0x1c81b70;
constexpr VAddr CancelButton = 0x1c81b74;

// void FUN_01394df0(u64* handle): makes a clip handle and its clip.
constexpr VAddr MakeHandle = 0x1394df0;
// void FUN_01394ed0(handle): ends a clip handle, which the heap then frees.
constexpr VAddr EndClip = 0x1394ed0;
// void FUN_013db4a0(bindings, slot, key) and FUN_013db1a0(float width, bindings, key): name the
// key a clip's text slot shows and the text's width, before the clip loads.
constexpr VAddr BindText = 0x13db4a0;
constexpr VAddr BindWidth = 0x13db1a0;
// void FUN_013e10f0(request, clip, asset, name): loads a clip. The request's callback runs when
// its last reference is dropped.
constexpr VAddr LoadClip = 0x13e10f0;
// void FUN_013df9d0(clip, canvas, 0, width, height): sets the canvas a clip draws on.
constexpr VAddr SetCanvas = 0x13df9d0;
// void FUN_01395160(handle): a clip handle's frame.
constexpr VAddr TickClip = 0x1395160;
// void FUN_01395e30(clip, u32 node, const float* offset): moves a clip's node.
constexpr VAddr MoveNode = 0x1395e30;
// FUN_013e0e20(float speed, float start, clip, u32 node, u32 animation): plays a node's animation.
constexpr VAddr Play = 0x13e0e20;
// entry FUN_013967a0(handle, u32 node, u32 index): the text a clip handle shows at a node, made
// when the node has fewer than index + 1 of them. FUN_01390fb0(text, key) sets its key; the text
// looks its record up again at its next frame.
constexpr VAddr AttachText = 0x13967a0;
constexpr VAddr SetTextKey = 0x1390fb0;
// The interface's heap, and its posix_memalign and free.
constexpr VAddr Heap = 0x1cdf970;
constexpr VAddr HeapAlign = 0x17f56f0;
constexpr VAddr HeapFree = 0x17f56b0;
// The canvas the interface's clips draw on, 1920 x 1080.
constexpr VAddr Canvas = 0x1eeeb70;

// A menu's input: the buttons pressed this frame, the ones held, the ones that repeat while held,
// and whether the menu reads them.
constexpr u64 InputPressed = 0x08;
constexpr u64 InputHeld = 0x0c;
constexpr u64 InputRepeated = 0x80;
constexpr u64 InputEnabled = 0x18c;
// The d-pad's and the left stick's bits together.
constexpr u32 OptionsButton = 0x4000;
constexpr u32 UpButtons = 0x800400;
constexpr u32 DownButtons = 0x1001000;
constexpr u32 LeftButtons = 0x2002000;
constexpr u32 RightButtons = 0x4000800;

// A System Menu row: its clip handle, a button row's list of its nodes, and its load: RowReady once
// its clip loaded.
constexpr u64 RowHandle = 0x10;
constexpr u64 RowNodeList = 0x18;
constexpr u64 RowLoad = 0x38;
constexpr s32 RowReady = 2;
constexpr size_t ButtonRowBytes = 0x48;
// A button row's length from 0 to 1, which widens its text from 370 to 470 pixels.
constexpr u64 RowLength = 0x44;
// void FUN_01307660(row): ends a button row's clip handle and frees its node list; the row stays.
constexpr VAddr EndRow = 0x1307660;
// void FUN_01307790(row, mode): plays a button row's slide: in, out, back to rest or the press.
constexpr VAddr AnimateRow = 0x1307790;
constexpr u32 SlideIn = 0;
constexpr u32 SlideOut = 1;

// The start of the keys of a button row's texts in GR2port's rows, before the English text: its
// caption, its value in the selected look and its value in the plain look.
constexpr std::string_view LabelPrefix = "gr2port_gfx_l_";
constexpr std::string_view SelectedValuePrefix = "gr2port_gfx_v1_";
constexpr std::string_view PlainValuePrefix = "gr2port_gfx_v2_";

// A clip handle: the clip, its tracks and the texts attached to its nodes.
constexpr u64 HandleClip = 0x00;
constexpr u64 HandleFirstTrack = 0x10;
constexpr u64 HandleLastTrack = 0x18;
constexpr u64 HandleFirstText = 0x30;
constexpr u64 HandleLastText = 0x38;

// A clip: the node it hangs from, its resource, its own nodes and the state of each node's
// animation.
constexpr u64 ClipParent = 0xb0;
constexpr u64 ClipResource = 0xa0;
constexpr u64 ClipNodes = 0x100;
constexpr u64 ClipNodeStates = 0x138;

constexpr u32 NoNode = 0x8cde0001;

// A text record's header, which its text follows.
constexpr size_t RecordHeader = 0x1c;

// One track of a clip handle: the index of its animation that plays, its node and its animations.
struct Track {
    u32 current;
    u32 node;
    u8 reversed;
    u8 unused[15];
    const u32* first;
    const u32* last;
    u64 capacity;
};
static_assert(sizeof(Track) == 0x30);

// An attached text: its node, its number among the node's texts, then the text.
struct AttachedText {
    u32 node;
    u32 index;
    u64 text;
};
static_assert(sizeof(AttachedText) == 0x10);

// A clip's node. A clip that hangs from a node takes the node's world matrix, four rows of four
// floats with the translation last, and, in a draw that asks for it, the node's opacity.
struct alignas(32) Node {
    u8 head[0x80];
    std::array<float, 16> world;
    u8 pad[8];
    float opacity;
    u8 tail[0x14];
};
static_assert(sizeof(Node) == 0xe0);

/// The game's text style, as its text draws take it. FillStyle sets the font, size and colours of
/// a key's record; the alignment and the box's width stay the caller's.
struct alignas(16) TextStyle {
    u64 magic = 0x73636667;
    s32 alignment = 4;
    float box_width = 300.0f;
    float line = 1.0f;
    std::array<u8, 0x2c> unused{};
    std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};
    float opacity = 1.0f;
    float size = 1.2f;
    std::array<float, 3> edge{};
    float edge_opacity = 1.0f;
    s32 edge_kind = 2;
    u32 tail = 0;
};
static_assert(sizeof(TextStyle) == 0x70);

/// The game's function that finds a text by its key, and a clip handle's draw function.
using FindTextFunction = u64 PS4_SYSV_ABI (*)(u64 texts, const char* key);
using DrawFunction = void PS4_SYSV_ABI (*)(u64 handle, u64 context);
using RowFunction = void PS4_SYSV_ABI (*)(u64 row);
using RowModeFunction = void PS4_SYSV_ABI (*)(u64 row, u32 mode);

/// Keeps the base the game's executable loaded at; Game takes addresses from it.
void SetBase(VAddr module_base);

/// The address the game's GoldHEN address has in this process.
VAddr Game(VAddr address);

/// A function of the game, which a call runs through Core::Recompiled::Call.
template <typename Function>
struct GameFunction {
    Function function;

    template <typename... Args>
    auto operator()(Args... args) const {
        return Core::Recompiled::Call(function, args...);
    }
};

/// The game's function at a GoldHEN address.
template <typename Function>
GameFunction<Function> Call(VAddr address) {
    return {reinterpret_cast<Function>(Game(address))};
}

/// Makes a button row in the ButtonRowBytes zeros at row, as the System Menu makes its own: its
/// clip shows keys[0] while selected, keys[1] otherwise and the caption keys[2], if any. The game
/// reads the keys until the row is RowReady. The length, 0 to 1, widens the text's room.
bool MakeButtonRow(VAddr row, const std::array<std::string, 3>& keys, float length);

/// The record of text in the style of the game's record model.
std::vector<u8> MakeRecord(u64 model, std::string_view text);

/// English text in the language the game shows, which can differ from the console's.
std::string Shown(std::string_view english);

/// The console language whose table holds the text the game shows, or -1 for English.
int ShownLanguage();

/// Whether the game decides with Circle, as in its Japanese and Asian regions; false until hooked.
bool CircleDecides();

/// The pad bit of a button whose bit number the game keeps at number.
u32 ButtonBit(VAddr number);

void Sound(u32 sound);

/// Opens the game's dialog with the text of key. Kind 1 asks Yes or No, with choice first.
void OpenDialog(const char* key, s32 kind, s32 choice);

/// The open dialog's answer: -1 while it is open, then the number of the choice.
s32 Answer();

/// Starts an animation of a clip handle's track.
void PlayTrack(u64 handle, size_t track_index, size_t animation);

/// Whether a clip handle's track plays its animation, as the game's own pages test it.
bool Playing(u64 handle, size_t track_index, size_t animation);

/// Index of the node with the name hash in a clip's resource, or NoNode.
u32 FindNode(u64 clip, u32 hash);

/// Fills style from the record of key and returns the record's text, or nullptr when the game has
/// no record of key.
const char* FillStyle(TextStyle& style, const char* key, std::span<char> buffer);

/// The width and height text takes in style, in pixels of the 1920 x 1080 canvas at scale 1. A
/// style with a box no wider than the text gives the box's width. Lines break only at '\n'.
std::array<float, 2> MeasureText(TextStyle& style, const char* text);

/// Queues text in style for the frame, scaled, at the canvas pixel x, y.
void QueueText(TextStyle& style, const char* text, float x, float y, float scale);

} // namespace Gr2Port::MenuKit
