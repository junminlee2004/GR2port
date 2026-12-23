// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <bit>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <fmt/format.h>

#include "common/memory_patcher.h"
#include "core/game_check/engine_patches.h"
#include "core/game_check/game_patches.h"

namespace Gr2Port::GamePatches {

namespace {

// Each of the game's three views has a pool for a frame's draw items and their sort keys and one
// for the items' constants. A model joins a frame only while both have room, so which models show
// flickers when they are full. The instructions that allocate and store a pool's size end with it.
struct FramePool {
    u64 size_stored;
    std::string_view store;
    u64 size_passed;
    std::string_view pass;
    u32 bytes;
    u32 growth;
};
constexpr std::array FramePools{
    FramePool{0x0141d889, "c7835c0b0000", 0x0141d864, "b9", 0x400000, 5},
    FramePool{0x0141d7c1, "c783880b0000", 0x0141d7d4, "b9", 0x600000, 9},
};

// Each frame FUN_01421f60 cuts a view's lists, each a fixed room, out of the constants pool. The
// instanced BG_Main items have two blocks (FUN_0141d350, bounded in FUN_01401730, FUN_0084b700).
// A LimitSite is an instruction that ends with a list's size, or its count, one less or one more.
struct LimitSite {
    u64 address;
    std::string_view opcode;
    u32 entries;
    u32 entry_bytes;
    s32 beyond;
};
constexpr u32 LimitGrowth = 2;
constexpr u32 Lights = 1024;
constexpr u32 Decals = 1024;
constexpr u32 Lists = 256;
constexpr u32 Batches = 0x10000;
constexpr std::array LimitSites{
    // Point lights of 48 bytes: the room, the four places that add one, the end clamp's value
    // (decals' too) and its bound.
    LimitSite{0x014265c8, "b9", Lights, 48, 0},
    LimitSite{0x0141de22, "3d", Lights, 1, 0},
    LimitSite{0x0141e10e, "3d", Lights, 1, -1},
    LimitSite{0x014291c2, "81fa", Lights, 1, -1},
    LimitSite{0x01429353, "4181f9", Lights, 1, -1},
    LimitSite{0x0142a3c8, "ba", Lights, 1, 0},
    LimitSite{0x0142a3d8, "81f9", Lights, 1, 1},
    // World decals of 176 bytes: the room, the two places that add one, the end bound.
    LimitSite{0x0142660c, "be", Decals, 176, 0},
    LimitSite{0x0141e413, "3d", Decals, 1, 0},
    LimitSite{0x0141e71a, "3d", Decals, 1, -1},
    LimitSite{0x0142a3ed, "81f9", Decals, 1, 1},
    // Spheres of 32 bytes, the +0xc50 list of 32 and the +0xc70 list of 208: rooms, the places
    // that add one, end bounds, and the end clamp's shared value.
    LimitSite{0x014265d0, "bf", Lists, 32, 0},
    LimitSite{0x0141f3d3, "81fb", Lists, 1, -1},
    LimitSite{0x0141f556, "4181f8", Lists, 1, -1},
    LimitSite{0x0142a440, "81f9", Lists, 1, 1},
    LimitSite{0x014265d5, "ba", Lists, 32, 0},
    LimitSite{0x0142a467, "81f9", Lists, 1, 1},
    LimitSite{0x0142666a, "be", Lists, 208, 0},
    LimitSite{0x0141ea80, "81f9", Lists, 1, 0},
    LimitSite{0x0141eca6, "81f9", Lists, 1, -1},
    LimitSite{0x0142a419, "81f9", Lists, 1, 1},
    LimitSite{0x0142a3cd, "be", Lists, 1, 0},
    // Batch list entries of 8 bytes: its two blocks, where an item joins, the submit's clamp
    // value and bound.
    LimitSite{0x0141d43a, "b9", Batches, 8, 0},
    LimitSite{0x0141d47c, "b9", Batches, 8, 0},
    LimitSite{0x01401ad3, "81ff", Batches, 1, -1},
    LimitSite{0x0084be1d, "ba", Batches, 1, 0},
    LimitSite{0x0084be25, "81f9", Batches, 1, 1},
};

// The physics world holds PhysicsBodies bodies and as many motions, a count one instruction loads;
// with none left the game stops at Havok's "Body buffer is full". Its heap comes out of one block
// of direct memory, and a larger one leaves the game's "User Other Malloc" heap less.
constexpr u64 PhysicsBodyCount = 0x014e6705;
constexpr std::string_view CountLoaded = "b9";
constexpr u32 PhysicsBodies = 0x1c00;
constexpr u64 PhysicsHeapSize = 0x018a9878;
constexpr u64 PhysicsHeapBytes = 0x0a000000;
// The megabytes more of heap that the world of four times the game's bodies or more takes.
constexpr u64 PhysicsHeapGrowth = 160;

// The menus' plates are meshes that bones stretch. Each of three frames in flight has a block of
// MenuBoneBytes for their matrices, and once one frame needs more the game draws them without bones
// until it closes. MenuBoneOffsets holds the offsets of the second and the third block.
constexpr u64 MenuBoneBlocks = 0x0119f917;
constexpr std::string_view BlocksLoaded = "b9";
constexpr u64 MenuBoneBlock = 0x0119f928;
constexpr std::string_view BlockStored = "c74308";
constexpr u64 MenuBoneOffsets = 0x018963c0;
constexpr u32 MenuBoneBytes = 0x4800;
constexpr u32 MenuBoneGrowth = 4;

// The game makes at most 300 cloth (SoftBody) records a frame. Past that, cloth that casts only a
// shadow can take a visible mesh's record, which then freezes. One compare holds the limit. The
// renderer's room for cloth jobs fits this limit and the records made past the compare.
constexpr u64 ClothRecordsCompare = 0x014209d6;
constexpr u32 ClothRecords = 992;

// A gravity slide kick that hits scales the slide's velocity by powf(factor, game step * 30).
// Lunar's factor is -0.3, so away from 30 fps the power is not a number and the game hangs. With
// the call skipped the factor applies as it is.
constexpr u64 SlideKickPower = 0x008be47e;
constexpr std::string_view CallSkipped = "0f1f440000";

// A photo is the middle 1024 x 1024 of a 1920 x 1080 frame: its mesh samples the frame between
// these columns and rows, and the game's test of a point in the photo takes the same ones.
constexpr std::array<u64, 2> PhotoLeft{0x018adc4c, 0x018adca4};
constexpr std::array<u64, 2> PhotoRight{0x018adc78, 0x018adcd0};
constexpr std::array<u64, 2> PhotoTop{0x018adca8, 0x018adcd4};
constexpr std::array<u64, 2> PhotoBottom{0x018adc50, 0x018adc7c};
constexpr u64 PhotoTestColumns = 0x018c2bf8;
constexpr u64 PhotoTestRows = 0x018c2c00;
constexpr float TestWidth = 1920.0f;
constexpr float TestHeight = 1080.0f;
constexpr float PhotoHalfWidth = 512.0f / TestWidth;
constexpr float PhotoHalfHeight = 512.0f / TestHeight;

// The photo album shows the newest AlbumPhotos photos, 1000 in the game. Each instruction here ends
// with the word it compares or loads.
constexpr s32 AlbumPhotos = 5000;
struct AlbumWord {
    u64 address;
    std::string_view opcode;
    s32 value;
};
constexpr std::array AlbumWords{
    AlbumWord{0x014cc833, "b8", -AlbumPhotos},
    AlbumWord{0x014cc838, "4881f9", AlbumPhotos + 1},
    AlbumWord{0x014cc83f, "41bd", AlbumPhotos},
    AlbumWord{0x017813fb, "81fa", AlbumPhotos},
    AlbumWord{0x01781401, "41bd", AlbumPhotos},
    AlbumWord{0x01781447, "81fb", AlbumPhotos - 1},
    AlbumWord{0x017816f1, "81fa", AlbumPhotos},
    AlbumWord{0x017816f7, "b8", AlbumPhotos},
    AlbumWord{0x01781721, "81fb", AlbumPhotos - 1},
    AlbumWord{0x01782c89, "81fa", AlbumPhotos - 1},
    AlbumWord{0x01783a90, "81fa", AlbumPhotos - 1},
    // The camera takes a photo while the photos it has counted since the album's last listing are
    // fewer than this.
    AlbumWord{0x011aea74, "813d2630ad00", std::numeric_limits<s32>::max()},
};

// The game's save code gives every slot past 19 the folder name "system" and the size of slot 20,
// its settings save. With these compares and the moves and jumps after them, slot 20 alone takes
// them, in the five makers of a slot's folder name and size (FUN_0086ada0 to FUN_0086c350). The
// maker of a save's title then keeps any slot but 20 as the one the game's extra data follows.
struct SaveSlotBytes {
    u64 address;
    std::string_view bytes;
};
constexpr std::array SaveSlotPatches{
    SaveSlotBytes{0x0086ae52, "4183f814"},
    SaveSlotBytes{0x0086ae5d, "480f44c8"},
    SaveSlotBytes{0x0086b075, "4183f814"},
    SaveSlotBytes{0x0086b089, "480f44c8"},
    SaveSlotBytes{0x0086b0a3, "480f44c8"},
    SaveSlotBytes{0x0086b1bf, "4183f814"},
    SaveSlotBytes{0x0086b1c3, "480f44c8"},
    SaveSlotBytes{0x0086bb3a, "4183f814"},
    SaveSlotBytes{0x0086bb5c, "480f44c8"},
    SaveSlotBytes{0x0086bb79, "833d5049470114"},
    SaveSlotBytes{0x0086bbaa, "7405"},
    SaveSlotBytes{0x0086c045, "4183f814"},
    SaveSlotBytes{0x0086c049, "480f44c8"},
    SaveSlotBytes{0x0086c05a, "833d6f44470114"},
    SaveSlotBytes{0x0086c08b, "7405"},
    SaveSlotBytes{0x0086c3df, "4183f814"},
    SaveSlotBytes{0x0086c3e3, "480f44c8"},
    SaveSlotBytes{0x0086c3f6, "833dd340470114"},
    SaveSlotBytes{0x0086c427, "7405"},
    SaveSlotBytes{0x0095d172, "83fb14"},
    SaveSlotBytes{0x0095d17e, "7406"},
    // The search behind each list of saves (FUN_0086a750) walks the names it set, not every name
    // it found, which runs past a list that holds fewer names than there are saves.
    SaveSlotBytes{0x0086a811, "448b742434"},
    SaveSlotBytes{0x0086a85c, "ff4c2434"},
    SaveSlotBytes{0x0086a869, "8b4c2434"},
};
// The save list (FUN_008688f0) takes room for a name for each slot below the bound it passes to
// its search, and the save list's walk to a free slot (FUN_00869490) offers a new save to the
// slot NewSaveLimit holds, one byte compared as a signed one.
constexpr u64 SaveListBytes = 0x00868910;
constexpr u64 SaveListBoundPassed = 0x0086894b;
constexpr u32 SaveNameBytes = 0x20;
static_assert(LastSaveSlot <= 0x7f);

} // namespace

void QueueBytes(u64 address, std::string bytes) {
    MemoryPatcher::AddPatchToQueue({
        .gameSerial = "*",
        .modNameStr = "Level of detail",
        .offsetStr = fmt::format("{:#x}", address),
        .valueStr = std::move(bytes),
        .isOffset = false,
        .littleEndian = false,
        .patchMask = MemoryPatcher::PatchMask::None,
        .maskOffset = 0,
    });
}

std::string WordBytes(u32 bits) {
    return fmt::format("{:02x}{:02x}{:02x}{:02x}", bits & 0xff, bits >> 8 & 0xff, bits >> 16 & 0xff,
                       bits >> 24);
}

std::string FloatBytes(float value) {
    return WordBytes(std::bit_cast<u32>(value));
}

void QueueFramePools() {
    for (const FramePool& pool : FramePools) {
        const std::string size = WordBytes(pool.bytes * pool.growth);
        QueueBytes(pool.size_stored, std::string(pool.store) + size);
        QueueBytes(pool.size_passed, std::string(pool.pass) + size);
    }
}

void QueueGameLimits() {
    for (const LimitSite& site : LimitSites) {
        const u32 value = site.entries * LimitGrowth * site.entry_bytes + site.beyond;
        QueueBytes(site.address, std::string(site.opcode) + WordBytes(value));
    }
}

void QueuePhysicsWorld(u32 percent) {
    QueueBytes(PhysicsBodyCount,
               std::string(CountLoaded) + WordBytes(PhysicsBodies * percent / 100));
    const u64 heap = PhysicsHeapBytes + (PhysicsHeapGrowth << 20);
    QueueBytes(PhysicsHeapSize,
               WordBytes(static_cast<u32>(heap)) + WordBytes(static_cast<u32>(heap >> 32)));
}

void QueueMenuBones() {
    const u32 block = MenuBoneBytes * MenuBoneGrowth;
    QueueBytes(MenuBoneBlocks, std::string(BlocksLoaded) + WordBytes(block * 3));
    QueueBytes(MenuBoneBlock, std::string(BlockStored) + WordBytes(block));
    QueueBytes(MenuBoneOffsets,
               WordBytes(block) + WordBytes(0) + WordBytes(block * 2) + WordBytes(0));
}

void QueueClothRecords() {
    QueueBytes(ClothRecordsCompare, "3d" + WordBytes(ClothRecords - 1));
}

void QueueSlideKick() {
    QueueBytes(SlideKickPower, std::string(CallSkipped));
}

void QueuePhotoAlbum() {
    for (const AlbumWord& word : AlbumWords) {
        QueueBytes(word.address,
                   std::string(word.opcode) + WordBytes(static_cast<u32>(word.value)));
    }
}

void QueueSaveSlots() {
    for (const SaveSlotBytes& patch : SaveSlotPatches) {
        QueueBytes(patch.address, std::string(patch.bytes));
    }
    QueueBytes(SaveListBytes, "b9" + WordBytes(SaveListBound * SaveNameBytes));
    QueueBytes(SaveListBoundPassed, "be" + WordBytes(SaveListBound));
    QueueBytes(NewSaveLimit, fmt::format("{:02x}", LastSaveSlot));
}

void QueuePhotoSquare(float aspect) {
    constexpr float Layout = 16.0f / 9.0f;
    if (aspect == Layout) {
        return;
    }
    const auto queue = [](std::span<const u64> low, std::span<const u64> high, u64 test, float half,
                          float size) {
        for (const u64 at : low) {
            QueueBytes(at, FloatBytes(0.5f - half));
        }
        for (const u64 at : high) {
            QueueBytes(at, FloatBytes(0.5f + half));
        }
        QueueBytes(test, FloatBytes((0.5f - half) * size) + FloatBytes((0.5f + half) * size));
    };
    if (aspect > Layout) {
        queue(PhotoLeft, PhotoRight, PhotoTestColumns, PhotoHalfWidth * Layout / aspect, TestWidth);
    } else {
        queue(PhotoTop, PhotoBottom, PhotoTestRows, PhotoHalfHeight * aspect / Layout, TestHeight);
    }
}

} // namespace Gr2Port::GamePatches
