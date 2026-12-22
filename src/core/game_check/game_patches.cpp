// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <vector>
#include <fmt/format.h>
#include <pugixml.hpp>

#include "common/logging/log.h"
#include "common/memory_patcher.h"
#include "core/core_settings.h"
#include "core/game_check/game_check.h"
#include "core/game_check/game_patches.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/window.h"

namespace Gr2Port::GamePatches {

namespace {

// The frame rate patches of every version, which the frame rate setting alone turns on.
bool IsFrameRatePatch(std::string_view name) {
    return name.find("fps v5.0") != std::string_view::npos ||
           name.find("fps v6.0") != std::string_view::npos;
}

bool IsResolutionPatch(std::string_view category) {
    return category.starts_with("Resolution/");
}

std::string_view FrameRatePatch(u32 fps) {
    const auto rate = std::ranges::find(FrameRates, fps, &FrameRate::fps);
    return rate != FrameRates.end() ? rate->patch : std::string_view{};
}

const Aspect& ChosenAspect(const std::string& name) {
    const auto aspect = std::ranges::find(Aspects, std::string_view{name}, &Aspect::name);
    return aspect != Aspects.end() ? *aspect : Aspects.front();
}

// The render size called name, else the game's own 1080p.
const RenderSize& ChosenSize(const std::string& name) {
    const auto size = std::ranges::find(RenderSizes, std::string_view{name}, &RenderSize::name);
    return size != RenderSizes.end()
               ? *size
               : *std::ranges::find(RenderSizes, std::string_view{"1080p"}, &RenderSize::name);
}

// Whether a resolution patch's name holds the chosen size: "<width>x" for the aspects narrower
// than 16:9, which keep the 16:9 width, else "x<height>".
bool IsChosenSize(std::string_view name, const Aspect& aspect, const std::string& size) {
    const RenderSize& chosen = ChosenSize(size);
    const bool narrow = aspect.ratio < 16.0f / 9.0f;
    const std::string tag =
        narrow ? std::to_string(chosen.columns) + "x" : "x" + std::to_string(chosen.lines);
    for (size_t at = name.find(tag); at != std::string_view::npos; at = name.find(tag, at + 1)) {
        const size_t next = narrow ? at - 1 : at + tag.size();
        if ((narrow ? at == 0 : next == name.size()) || name[next] < '0' || name[next] > '9') {
            return true;
        }
    }
    return false;
}

// The picture a resolution patch's name gives: its first "<width>x<height>", as in "4:3
// 1920x1440", "Ultrawide 21:9 (7:3) 1680x720" or "Resolution 2560x1440 (1440p, 16:9)".
std::optional<Picture> PictureOfName(std::string_view name) {
    const char* const last = name.data() + name.size();
    for (size_t at = 0; at < name.size(); at++) {
        const auto digit = [&name](size_t i) { return name[i] >= '0' && name[i] <= '9'; };
        if (!digit(at) || (at > 0 && digit(at - 1))) {
            continue;
        }
        Picture picture{};
        const auto [x, width_error] = std::from_chars(name.data() + at, last, picture.width);
        if (width_error != std::errc{} || x == last || *x != 'x') {
            continue;
        }
        const auto [rest, height_error] = std::from_chars(x + 1, last, picture.height);
        if (height_error == std::errc{} && picture.width != 0 && picture.height != 0) {
            return picture;
        }
    }
    return std::nullopt;
}

// The aspect whose ratio is nearest the picture's.
const Aspect& NearestAspect(Picture picture) {
    const float ratio = static_cast<float>(picture.width) / static_cast<float>(picture.height);
    const auto off = [ratio](const Aspect& aspect) {
        return std::abs(std::log(aspect.ratio / ratio));
    };
    return *std::ranges::min_element(Aspects, {}, off);
}

// The resolution patch that a picture of the window's size starts from: of the aspect nearest the
// picture's, the smallest one with as many pixels, else the largest. Its lines hold the code around
// the size's fields, the screen drawing's fit of the aspect, the heap's size, and its note the
// extra direct memory.
pugi::xml_node DonorPatch(const pugi::xml_document& doc, Picture picture) {
    const Aspect& aspect = NearestAspect(picture);
    const u64 pixels = u64{picture.width} * picture.height;
    pugi::xml_node smallest_holding;
    u64 smallest_pixels = 0;
    pugi::xml_node largest;
    u64 largest_pixels = 0;
    for (const pugi::xml_node patch : doc.child("Patch").children("Metadata")) {
        if (std::string_view{patch.attribute("Category").value()} != aspect.category) {
            continue;
        }
        const std::optional<Picture> size = PictureOfName(patch.attribute("Name").value());
        if (!size) {
            continue;
        }
        const u64 count = u64{size->width} * size->height;
        if (count >= pixels && (!smallest_holding || count < smallest_pixels)) {
            smallest_holding = patch;
            smallest_pixels = count;
        }
        if (count > largest_pixels) {
            largest = patch;
            largest_pixels = count;
        }
    }
    return smallest_holding ? smallest_holding : largest;
}

// The resolution patch that applies: with an internal render size the window's picture's
// DonorPatch, else the chosen one. Null when none applies, at the game's own 1080p.
pugi::xml_node ResolutionPatch(const pugi::xml_document& doc) {
    if (Settings::Get().game.render_internal) {
        return DonorPatch(doc, OutputPicture());
    }
    for (const pugi::xml_node patch : doc.child("Patch").children("Metadata")) {
        const std::string_view category = patch.attribute("Category").value();
        if (IsResolutionPatch(category) &&
            IsEnabled(patch.attribute("Name").value(), category, false)) {
            return patch;
        }
    }
    return {};
}

// The extra direct memory, in MB, that the applying resolution patch's note asks for.
int ResolutionDmem() {
    constexpr std::string_view Needs = "Additional DMem Allocation ";
    pugi::xml_document doc;
    const std::string_view xml = GameCheck::PatchXml();
    if (!doc.load_buffer(xml.data(), xml.size())) {
        return 0;
    }
    const pugi::xml_node patch = ResolutionPatch(doc);
    if (!patch) {
        return 0;
    }
    const std::string_view note = patch.attribute("Note").value();
    const size_t at = note.find(Needs);
    int dmem = 0;
    if (at != std::string_view::npos) {
        const std::string_view digits = note.substr(at + Needs.size());
        std::from_chars(digits.data(), digits.data() + digits.size(), dmem);
    }
    return dmem;
}

// The game's level of detail distances, in metres: its scene starts with these two rows of the
// executable, Level0 to Level7 each. A model at or past Level i of its row draws its meshes of
// level i + 1. The world's models take the first row; the characters' take the second, whose
// Level3 to Level7 no distance reaches.
constexpr u64 WorldDetailRow = 0x018af120;
constexpr u64 CharacterDetailRow = 0x018af140;
constexpr std::array WorldDetail{0.0f, 35.0f, 55.0f, 80.0f, 110.0f, 145.0f, 185.0f, 230.0f};
constexpr std::array CharacterDetail{0.0f, 15.0f, 25.0f};

// Some plants, the stocky palms of Lei Havina among them, grow their leaves from curves. Their one
// drawing function (0x13f9530) draws their twigs up to LeafTwigs metres from the eye, takes the
// bends out of a leaf from LeafBends[0] to LeafBends[1], where it is flat, and takes leaves off a
// branch from LeafCount[0] to LeafCount[1], where two are left. The executable holds LeafTwigs
// squared, and for each range its negated start and the inverse of its length, all read only there.
constexpr u64 LeafTwigsSquare = 0x018c4e7c;
constexpr u64 LeafBendsStart = 0x018c4e8c;
constexpr u64 LeafBendsInverse = 0x018c4e90;
constexpr u64 LeafCountStart = 0x018c4e98;
constexpr u64 LeafCountInverse = 0x018c4e9c;
constexpr float LeafTwigs = 30.0f;
constexpr std::array LeafBends{10.0f, 40.0f};
constexpr std::array LeafCount{50.0f, 150.0f};

// An area of the world, an island of the city or a part of one, shows its detailed models while
// the player is inside its box grown by a margin, and its low model outside. The margins are nine
// floats of the executable, three for each kind of area that lua/area/areaAttrs.evd names enter,
// dummyonly and root: the box's scale, the margin in metres and the margin in Hekseville. At its
// start the game stores the file's values over them, each kind with three instructions of eight
// bytes: AreaMarginStores. AreaMarginsOfFile are that file's values.
constexpr u64 AreaMargins = 0x01c80a70;
constexpr std::array<u64, 3> AreaMarginStores{0x0098284e, 0x00982881, 0x009828a5};
constexpr std::array AreaMarginsOfFile{1.0f,  80.0f, 50.0f,  1.0f,  100.0f,
                                       70.0f, 1.0f,  130.0f, 110.0f};
constexpr std::string_view ThreeStoresSkipped = "0f1f8400000000000f1f8400000000000f1f840000000000";
// The megabytes of the game's heap for meshes and textures that each percent of margin above
// 100 may fill.
constexpr u32 AreaHeapMegabytesPerPercent = 5;
// The areas also fill the game's heap "User FragmentationFactor Malloc", and a full one hands the
// game's vectors (FUN_017deff0) a null pointer that they copy into. FUN_00866ff0 gives the heap
// all but 168 MiB of the flexible memory free at the game's start, so each percent of margin
// above 100 adds this many megabytes of flexible memory, which the heap takes.
constexpr u32 AreaFlexibleMegabytesPerPercent = 1;

// A model with far culling on fades out of the frame once its centre is farther from the eye than
// FarCullRadii times the radius of its box, small props first: a chair at about 70 m, a bench at
// about 140 m. The game compares the squares, and this float of the executable is the square of
// FarCullRadii.
constexpr u64 FarCullSquare = 0x018c567c;
constexpr float FarCullRadii = 120.0f;

// A prop (a bench, table, chair, box, barrel or parasol) is in the game's frame only while the
// player's probe, a box PropProbeHalf on each side of the player, meets the prop's own box grown
// by PropPad on each side: about 40 m from the player on each axis, height included, whatever the
// eye sees. The pad is one float for a prop's first box (FUN_015f79e0) and one for its box after
// a move (FUN_015ff7a0); each has that one reader.
constexpr u64 PropPadAtStart = 0x018c74d4;
constexpr u64 PropPadOnMove = 0x018c7538;
constexpr float PropPad = 30.0f;
constexpr float PropProbeHalf = 10.0f;
// An area keeps its props in cells of 60 m, and hides a whole cell with its trees, benches and
// boxes while the probe misses the cell's box grown by this pad: four floats, one for each lane
// of the vector that FUN_0101c7a0, their one reader, adds. At the game's own settings it is
// PropPad too.
constexpr u64 PropCellPad = 0x0188b920;
// A prop the player can grab gets its collision PropGrabLead past the probe and half its size:
// a shorter pad would leave it colliding but not drawn.
constexpr float PropGrabLead = 10.0f;
// The smallest margin of an area, Hekseville's enter margin: an area further than its margin is
// taken down with its props at once, without their fade. The pad grows only as far as this
// margin does, so that props leave by their own fade first, as at the game's own settings.
constexpr float SmallestAreaMargin = 50.0f;
// An area makes its props (stalls, parasols, tables, benches) only once the player is within its
// parent's box grown by the event margin of lua/area/areaAttrs.evd, 40 m in Hekseville and 50 m
// elsewhere (FUN_0099b450); they then fade in all at once. FUN_00982340 stores the file's two
// values over these two floats of the executable, with one eight-byte instruction each.
constexpr u64 EventMargins = 0x01c80a60;
constexpr std::array<u64, 2> EventMarginStores{0x009828ee, 0x009828f6};
constexpr std::array EventMarginsOfFile{40.0f, 50.0f};
constexpr std::string_view StoreSkipped = "0f1f840000000000";

// The game draws its crowd's people within CrowdClip metres of the eye (cameraClip in
// mob_value.evd), past the props' reach at its own settings. They reach at most
// CrowdScaleMost times as far: collectPawnIdsByVolume (FUN_010bf4f0) keeps the ids of the
// people in a box in a stack array of 256 with no bound check, which more people overrun.
constexpr float CrowdClip = 80.0f;
constexpr float CrowdScaleMost = 2.0f;

// A larger crowd fills more of two per-frame buffers that the game takes from without a bound
// check: the crowd's two frame arenas, whose size two instructions pass to the allocator, and each
// view's pool of skinning palettes, whose size one instruction passes and one stores in the view.
constexpr std::array<u64, 2> CrowdArenas{0x0085656f, 0x008565c3};
constexpr u32 CrowdArenaBytes = 0x40000;
constexpr u64 PalettesSizePassed = 0x0141d80c;
constexpr u64 PalettesSizeStored = 0x0141d827;
constexpr u32 PalettesBytes = 0x100000;
constexpr u32 CrowdBufferGrowth = 4;

// The game makes a SoftBody (cloth) record a frame for at most 300 meshes, shadow casters among
// them, and the Max shadows cast cloth from far enough to want more: past the limit, cloth that
// casts only a shadow can take a visible mesh's record, which then freezes. One compare holds
// the limit. The renderer's room for cloth jobs grows to hold the new one, and the records that
// the game's parallel jobs make past the compare.
constexpr u64 ClothRecordsCompare = 0x014209d6;
constexpr u32 ClothRecords = 992;

// Queues a patch of the bytes, as hexadecimal digits, at address.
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

// Where the resolution patches' lines hold the picture's size: a line's address, the field's
// offset in the line, its form and the part of the size it holds. The other bytes of the lines are
// the same at every size.
enum class Form : u8 { U16, U32, F32 };
enum class Part : u8 {
    Width,
    Height,
    HalfWidth,
    HalfHeight,
    QuarterWidth,
    QuarterHeight,
    InverseWidth,
    InverseHeight,
};
struct SizeField {
    u64 address;
    u32 offset;
    Form form;
    Part part;
};
constexpr std::array SizeFields{
    SizeField{0x00846825, 0, Form::U16, Part::Height},
    SizeField{0x00846825, 4, Form::U16, Part::Height},
    SizeField{0x00846825, 8, Form::U16, Part::Width},
    SizeField{0x00846825, 12, Form::U16, Part::Width},
    SizeField{0x0084cad5, 0, Form::F32, Part::Width},
    SizeField{0x0084cad5, 7, Form::F32, Part::Height},
    SizeField{0x0085d8e0, 0, Form::U32, Part::Width},
    SizeField{0x0085d8e0, 6, Form::U32, Part::Height},
    SizeField{0x0085d9d9, 0, Form::U32, Part::Width},
    SizeField{0x0085d9d9, 6, Form::U32, Part::Height},
    SizeField{0x0119fa01, 0, Form::U32, Part::Width},
    SizeField{0x0119fa01, 6, Form::U32, Part::Width},
    SizeField{0x0119fa01, 11, Form::U32, Part::Height},
    SizeField{0x0119fa01, 16, Form::U32, Part::Height},
    SizeField{0x0119fa4f, 0, Form::U32, Part::QuarterWidth},
    SizeField{0x0119fa4f, 5, Form::U32, Part::QuarterHeight},
    SizeField{0x0119faa7, 0, Form::U32, Part::QuarterWidth},
    SizeField{0x0119faa7, 5, Form::U32, Part::QuarterHeight},
    SizeField{0x0119faff, 0, Form::U32, Part::QuarterWidth},
    SizeField{0x0119faff, 5, Form::U32, Part::QuarterHeight},
    SizeField{0x0119fb57, 0, Form::U32, Part::QuarterWidth},
    SizeField{0x0119fb57, 5, Form::U32, Part::QuarterHeight},
    SizeField{0x013de098, 0, Form::F32, Part::Width},
    SizeField{0x013de098, 8, Form::F32, Part::Height},
    SizeField{0x013de146, 0, Form::F32, Part::Width},
    SizeField{0x013de146, 9, Form::F32, Part::Height},
    SizeField{0x0142aa0b, 0, Form::U32, Part::Width},
    SizeField{0x0142aa0b, 5, Form::U32, Part::Height},
    SizeField{0x0142aa0b, 22, Form::U32, Part::Width},
    SizeField{0x0142aa0b, 33, Form::U32, Part::Height},
    SizeField{0x0142dff8, 0, Form::U32, Part::QuarterWidth},
    SizeField{0x0142dff8, 5, Form::U32, Part::QuarterHeight},
    SizeField{0x0142e023, 0, Form::U32, Part::QuarterWidth},
    SizeField{0x0142e023, 5, Form::U32, Part::QuarterHeight},
    SizeField{0x0142e070, 0, Form::U32, Part::QuarterWidth},
    SizeField{0x0142e070, 5, Form::U32, Part::QuarterHeight},
    SizeField{0x0142e0d5, 0, Form::U32, Part::QuarterWidth},
    SizeField{0x0142e0d5, 5, Form::U32, Part::QuarterHeight},
    SizeField{0x0150b4a7, 0, Form::F32, Part::Width},
    SizeField{0x0150b4a7, 7, Form::F32, Part::Height},
    SizeField{0x01888a20, 0, Form::F32, Part::Width},
    SizeField{0x01888a20, 4, Form::F32, Part::HalfHeight},
    SizeField{0x01888a20, 20, Form::F32, Part::HalfHeight},
    SizeField{0x01888a20, 32, Form::F32, Part::HalfWidth},
    SizeField{0x01888a20, 48, Form::F32, Part::HalfWidth},
    SizeField{0x01888a20, 52, Form::F32, Part::Height},
    SizeField{0x0189e630, 0, Form::F32, Part::Width},
    SizeField{0x0189e630, 4, Form::F32, Part::Height},
    SizeField{0x0189e630, 8, Form::F32, Part::InverseWidth},
    SizeField{0x0189e630, 12, Form::F32, Part::InverseHeight},
    SizeField{0x018b975c, 0, Form::F32, Part::HalfWidth},
    SizeField{0x018b975c, 4, Form::F32, Part::HalfHeight},
    SizeField{0x018b975c, 8, Form::F32, Part::Width},
    SizeField{0x018b975c, 12, Form::F32, Part::Height},
    SizeField{0x018bdf08, 0, Form::F32, Part::HalfWidth},
    SizeField{0x018bdf08, 4, Form::F32, Part::HalfHeight},
    SizeField{0x018bdf08, 8, Form::F32, Part::Width},
    SizeField{0x018bdf08, 12, Form::F32, Part::Height},
    SizeField{0x018c1388, 0, Form::F32, Part::HalfWidth},
    SizeField{0x018c1388, 4, Form::F32, Part::HalfHeight},
    SizeField{0x018c1388, 8, Form::F32, Part::Width},
    SizeField{0x018c1388, 12, Form::F32, Part::Height},
    SizeField{0x018c7e60, 0, Form::F32, Part::Width},
    SizeField{0x018c7e60, 4, Form::F32, Part::Width},
    SizeField{0x018c7e60, 8, Form::F32, Part::Height},
    SizeField{0x018c7e60, 12, Form::F32, Part::Height},
    SizeField{0x018c7e60, 16, Form::F32, Part::Width},
    SizeField{0x018c7e60, 20, Form::F32, Part::Width},
    SizeField{0x018c7e60, 24, Form::F32, Part::Height},
    SizeField{0x018c7e60, 28, Form::F32, Part::Height},
};

// The lines of the patches for aspects other than 16:9 that hold only the aspect's ratio, a float
// or four.
constexpr std::array<u64, 24> AspectLines{
    0x0085b42b, 0x00865cc3, 0x014d9dbb, 0x014d9fc9, 0x014da1eb, 0x01896d30, 0x01897960, 0x0189a2c0,
    0x0189b080, 0x0189b990, 0x0189bd90, 0x018a1130, 0x018c2ba0, 0x018c2be8, 0x018c3098, 0x018c3168,
    0x018c3198, 0x018c3260, 0x018c35ec, 0x018c365c, 0x018c36b8, 0x018c3714, 0x018c375c, 0x018c4ea4,
};

// Queues the resolution patch for a picture of the window's size: DonorPatch's lines with the
// picture's size in their size fields and its ratio in their aspect lines.
void QueueWindowPicture() {
    pugi::xml_document doc;
    const std::string_view xml = GameCheck::PatchXml();
    if (!doc.load_buffer(xml.data(), xml.size())) {
        return;
    }
    const Picture picture = OutputPicture();
    const pugi::xml_node donor = DonorPatch(doc, picture);
    if (!donor) {
        return;
    }
    const auto value = [picture](Part part) {
        const double width = picture.width;
        const double height = picture.height;
        switch (part) {
        case Part::Width:
            return width;
        case Part::Height:
            return height;
        case Part::HalfWidth:
            return width / 2.0;
        case Part::HalfHeight:
            return height / 2.0;
        // The quarter size's images hold the whole picture.
        case Part::QuarterWidth:
            return std::ceil(width / 4.0);
        case Part::QuarterHeight:
            return std::ceil(height / 4.0);
        case Part::InverseWidth:
            return 1.0 / width;
        case Part::InverseHeight:
            return 1.0 / height;
        }
        return 0.0;
    };
    const float ratio = static_cast<float>(picture.width) / static_cast<float>(picture.height);
    for (const pugi::xml_node line : donor.child("PatchList").children("Line")) {
        const u64 address = line.attribute("Address").as_ullong();
        const std::string_view digits = line.attribute("Value").value();
        std::vector<u8> bytes(digits.size() / 2);
        for (size_t i = 0; i < bytes.size(); i++) {
            std::from_chars(digits.data() + i * 2, digits.data() + i * 2 + 2, bytes[i], 16);
        }
        const auto put = [&bytes](u32 offset, const auto field) {
            if (offset + sizeof(field) <= bytes.size()) {
                std::memcpy(bytes.data() + offset, &field, sizeof(field));
            }
        };
        for (const SizeField& field : SizeFields) {
            if (field.address != address) {
                continue;
            }
            const double size = value(field.part);
            switch (field.form) {
            case Form::U16:
                put(field.offset, static_cast<u16>(size));
                break;
            case Form::U32:
                put(field.offset, static_cast<u32>(size));
                break;
            case Form::F32:
                put(field.offset, static_cast<float>(size));
                break;
            }
        }
        if (std::ranges::find(AspectLines, address) != AspectLines.end()) {
            for (u32 offset = 0; offset + sizeof(ratio) <= bytes.size(); offset += sizeof(ratio)) {
                put(offset, ratio);
            }
        }
        std::string hex;
        for (const u8 byte : bytes) {
            hex += fmt::format("{:02x}", byte);
        }
        QueueBytes(address, std::move(hex));
    }
    LOG_INFO(Loader, "GR2port: the picture is the window's {}x{}, from the patch \"{}\"",
             picture.width, picture.height, donor.attribute("Name").value());
}

// Queues the patch that writes a row's distances at percent of the game's; 100 keeps the row.
void QueueDetail(u64 row, std::span<const float> distances, u32 percent) {
    if (percent == 100) {
        return;
    }
    std::string bytes;
    for (const float distance : distances) {
        bytes += FloatBytes(distance * static_cast<float>(percent) / 100.0f);
    }
    QueueBytes(row, std::move(bytes));
}

// Above 100 percent, queues the patches that keep the plants' leaves whole to percent of the game's
// distances. At 100 and below they stay the game's, which already thins the leaves close by.
void QueueLeafDetail(u32 percent) {
    if (percent <= 100) {
        return;
    }
    const float scale = static_cast<float>(percent) / 100.0f;
    const float twigs = LeafTwigs * scale;
    QueueBytes(LeafTwigsSquare, FloatBytes(twigs * twigs));
    QueueBytes(LeafBendsStart, FloatBytes(-LeafBends[0] * scale));
    QueueBytes(LeafBendsInverse, FloatBytes(1.0f / ((LeafBends[1] - LeafBends[0]) * scale)));
    QueueBytes(LeafCountStart, FloatBytes(-LeafCount[0] * scale));
    QueueBytes(LeafCountInverse, FloatBytes(1.0f / ((LeafCount[1] - LeafCount[0]) * scale)));
}

// The props' pad at percent of the game's reach, which grows only as far as the areas' margins at
// far_percent.
float PropPadAt(u32 percent, u32 far_percent) {
    const float scale = static_cast<float>(percent) / 100.0f;
    const float far = static_cast<float>(std::max(far_percent, 100u)) / 100.0f;
    return std::clamp((PropProbeHalf + PropPad) * scale - PropProbeHalf, PropGrabLead,
                      PropPad + SmallestAreaMargin * (far - 1.0f));
}

// Queues the patches that write the far culling distance and the props' reach at percent of the
// game's; 100 keeps them.
void QueueObjectDistance(u32 percent, u32 far_percent) {
    if (percent == 100) {
        return;
    }
    const float scale = static_cast<float>(percent) / 100.0f;
    const float radii = FarCullRadii * scale;
    QueueBytes(FarCullSquare, FloatBytes(radii * radii));
    const float pad = PropPadAt(percent, far_percent);
    if (pad != PropPad) {
        QueueBytes(PropPadAtStart, FloatBytes(pad));
        QueueBytes(PropPadOnMove, FloatBytes(pad));
    }
    // An area makes its props as much further out as they reach, so they come in by their own
    // fade at that reach. The pad's clamp keeps this margin below the areas' own margins.
    const float reach = (PropProbeHalf + pad) / (PropProbeHalf + PropPad);
    if (reach > 1.0f) {
        std::string cell_pad;
        for (int lane = 0; lane < 4; ++lane) {
            cell_pad += FloatBytes(pad);
        }
        QueueBytes(PropCellPad, std::move(cell_pad));
        for (const u64 store : EventMarginStores) {
            QueueBytes(store, std::string(StoreSkipped));
        }
        QueueBytes(EventMargins, FloatBytes(EventMarginsOfFile[0] * reach) +
                                     FloatBytes(EventMarginsOfFile[1] * reach));
    }
}

// Queues the patches that give a crowd larger than the game's room in its unbounded buffers.
void QueueCrowdBuffers() {
    for (const u64 arena : CrowdArenas) {
        QueueBytes(arena, "b9" + WordBytes(CrowdArenaBytes * CrowdBufferGrowth));
    }
    const std::string palettes = WordBytes(PalettesBytes * CrowdBufferGrowth);
    QueueBytes(PalettesSizePassed, "b9" + palettes);
    QueueBytes(PalettesSizeStored, "c7839c0b0000" + palettes);
}

// Above 100 percent, queues the patches that grow the areas' margins to percent of the file's, so
// an area shows its detailed models from further away. The game's stores of the file's values are
// skipped and the grown values written in their place. At 100 and below the margins stay the
// file's: smaller ones leave the game less time to load an area before the player reaches it.
void QueueAreaMargins(u32 percent) {
    if (percent <= 100) {
        return;
    }
    for (const u64 stores : AreaMarginStores) {
        QueueBytes(stores, std::string(ThreeStoresSkipped));
    }
    std::string bytes;
    for (size_t i = 0; i < AreaMarginsOfFile.size(); ++i) {
        const bool scale = i % 3 == 0;
        bytes += FloatBytes(scale ? AreaMarginsOfFile[i]
                                  : AreaMarginsOfFile[i] * static_cast<float>(percent) / 100.0f);
    }
    QueueBytes(AreaMargins, std::move(bytes));
}

// The game keeps its meshes and textures in one heap of a fixed size, which it names VideoShared.
// Eight bytes of the executable hold the size, VideoHeapBytes as shipped; the patches for the
// largest pictures write up to 10 GiB there. Each area that shows its detailed models takes room
// in the heap, and when the heap is full the game copies a model into a null pointer. The heap
// lies at 0x500000000, below the threads' stacks, which the kernel lays downward from
// 0x7efff8000 (about 40 MiB of them in play): VideoHeapMost leaves them 768 MiB.
constexpr u64 VideoHeapSize = 0x0183e088;
constexpr u64 VideoHeapBytes = 0xba8d0000;
constexpr u64 VideoHeapMost = 0x2c0000000;
// The system heap's size sits in the eight bytes before, and a patch may write both at once.
constexpr u64 SystemHeapSize = 0x0183e080;

// The megabytes of the heap that margins grown to percent may fill beyond the game's own.
u32 AreaHeapMegabytes(u32 percent) {
    return percent <= 100 ? 0 : (percent - 100) * AreaHeapMegabytesPerPercent;
}

// The megabytes of flexible memory that margins grown to percent add.
u32 AreaFlexibleMegabytes(u32 percent) {
    return percent <= 100 ? 0 : (percent - 100) * AreaFlexibleMegabytesPerPercent;
}

// The heap's size as the chosen resolution patch leaves it.
u64 VideoHeapOfResolution() {
    pugi::xml_document doc;
    const std::string_view xml = GameCheck::PatchXml();
    if (!doc.load_buffer(xml.data(), xml.size())) {
        return VideoHeapBytes;
    }
    const auto little_endian = [](std::string_view digits) {
        u64 value = 0;
        for (size_t i = 0; i < 8; i++) {
            u8 byte = 0;
            std::from_chars(digits.data() + i * 2, digits.data() + i * 2 + 2, byte, 16);
            value |= u64{byte} << (i * 8);
        }
        return value;
    };
    if (const pugi::xml_node patch = ResolutionPatch(doc)) {
        u64 size = VideoHeapBytes;
        for (const pugi::xml_node line : patch.child("PatchList").children("Line")) {
            const u64 address = line.attribute("Address").as_ullong();
            const std::string_view value = line.attribute("Value").value();
            if (address == VideoHeapSize && value.size() >= 16) {
                size = little_endian(value);
            } else if (address == SystemHeapSize && value.size() >= 32) {
                size = little_endian(value.substr(16));
            }
        }
        return size;
    }
    return VideoHeapBytes;
}

// The shipped heap holds the game at 1080p. Each million pixels of picture beyond 1080p's takes
// 124 MB more of it for the game's render targets: on the title screen 449 MB are in use at
// 1920x1080, 649 MB at 2560x1440 and 1200 MB at 3840x2160.
constexpr s64 HeapBytesPerMillionPixels = 124LL << 20;
constexpr s64 PixelsOf1080p = 1920 * 1080;

// The megabytes the chosen picture needs beyond the heap its resolution patch leaves.
u32 PictureHeapMegabytes() {
    const Settings::Game game = Settings::Get().game;
    if (game.render_internal) {
        const Picture picture = OutputPicture();
        const s64 need = static_cast<s64>(VideoHeapBytes) +
                         (static_cast<s64>(picture.width) * picture.height - PixelsOf1080p) *
                             HeapBytesPerMillionPixels / 1'000'000;
        const s64 size = static_cast<s64>(VideoHeapOfResolution());
        return need > size ? static_cast<u32>((need - size + (1 << 20) - 1) >> 20) : 0;
    }
    const Aspect& aspect = ChosenAspect(game.aspect);
    const RenderSize& chosen = ChosenSize(game.render_size);
    // An aspect narrower than 16:9 keeps the 16:9 width, as its resolution patches do.
    const double width = aspect.ratio < 16.0f / 9.0f ? chosen.columns : chosen.lines * aspect.ratio;
    const s64 pixels = static_cast<s64>(width * width / aspect.ratio);
    const s64 need = static_cast<s64>(VideoHeapBytes) +
                     (pixels - PixelsOf1080p) * HeapBytesPerMillionPixels / 1'000'000;
    const s64 size = static_cast<s64>(VideoHeapOfResolution());
    return need > size ? static_cast<u32>((need - size + (1 << 20) - 1) >> 20) : 0;
}

// The areas' margins in percent of the file's: far_percent, as far as the heap can grow to hold
// them at the chosen picture.
u32 MarginPercent(u32 far_percent) {
    const u64 size = VideoHeapOfResolution() + (u64{PictureHeapMegabytes()} << 20);
    const u64 room = (VideoHeapMost - std::min(size, VideoHeapMost)) >> 20;
    return static_cast<u32>(std::min<u64>(far_percent, 100 + room / AreaHeapMegabytesPerPercent));
}

// The megabytes the heap grows by for the picture and for margins at percent; the heap never
// passes VideoHeapMost.
u32 VideoHeapGrowth(u32 percent) {
    const u64 size = VideoHeapOfResolution();
    const u64 wanted = u64{AreaHeapMegabytes(percent) + PictureHeapMegabytes()} << 20;
    return static_cast<u32>(std::min(wanted, VideoHeapMost - std::min(size, VideoHeapMost)) >> 20);
}

// Queues the patch that grows the heap by megabytes; none leaves it alone.
void QueueVideoHeap(u32 megabytes) {
    if (megabytes == 0) {
        return;
    }
    const u64 size = VideoHeapOfResolution() + (u64{megabytes} << 20);
    std::string bytes;
    for (u32 i = 0; i < 8; i++) {
        bytes += fmt::format("{:02x}", size >> (i * 8) & 0xff);
    }
    QueueBytes(VideoHeapSize, std::move(bytes));
}

// Each of the three views the game's frames take in turn holds a frame's draw items in one pool,
// with their sort keys at its end, and the items' constants in another. The view's maker passes
// each pool's size to the allocator and stores it in the view; a FramePool names both
// instructions, which end with the size. A model joins a frame only while both pools have room
// left, so in a frame with more models than they hold, which models show changes from one frame
// to the next. A level of detail setting at its finest puts that many models in a frame. Each pool
// grows to at least twice the most a frame took at the finest settings and a 150 field of view
// over Vendecentre from the photo tripod: 8.9 MB of items and 24.5 MB of constants.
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

// Queues the patches that grow both pools to their growth times their size.
void QueueFramePools() {
    for (const FramePool& pool : FramePools) {
        const std::string size = WordBytes(pool.bytes * pool.growth);
        QueueBytes(pool.size_stored, std::string(pool.store) + size);
        QueueBytes(pool.size_passed, std::string(pool.pass) + size);
    }
}

// Each frame the game cuts a view's lists of point lights, world decals, effector spheres and two
// lists the renderer leaves (+0xc50 and +0xc70) out of the constants pool, each a fixed room
// (FUN_01421f60). Where it adds to a list it checks the count against the room, and at the end it
// clamps every count once more; the spheres' clamp shares its value with both other lists of 256.
// The list of BG_Main items drawn instanced is two blocks the view's maker takes (FUN_0141d350),
// bounded where an item joins it (FUN_01401730) and in the submit (FUN_0084b700). A LimitSite is
// an instruction that ends with a list's room: the size of its entries, or its count, one less or
// one more. Each list gets LimitGrowth times the game's room.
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

// Queues the patches that give each list LimitGrowth times its room.
void QueueGameLimits() {
    for (const LimitSite& site : LimitSites) {
        const u32 value = site.entries * LimitGrowth * site.entry_bytes + site.beyond;
        QueueBytes(site.address, std::string(site.opcode) + WordBytes(value));
    }
}

// The game's physics world holds PhysicsBodies bodies and as many motions: one instruction of
// its maker loads the count for both, and ends with it. Each area that shows its detailed models
// or makes its props adds its bodies to the world, and with none left the game stops at Havok's
// "Body buffer is full". The world takes its memory from a heap of PhysicsHeapBytes, a size in
// eight bytes of the executable. The game gives that heap its share of one block of direct memory
// and the rest of the block to the heap it names "User Other Malloc", so a larger physics heap
// leaves that one less.
constexpr u64 PhysicsBodyCount = 0x014e6705;
constexpr std::string_view CountLoaded = "b9";
constexpr u32 PhysicsBodies = 0x1c00;
constexpr u64 PhysicsHeapSize = 0x018a9878;
constexpr u64 PhysicsHeapBytes = 0x0a000000;
// The megabytes more of heap that the world of four times the game's bodies or more takes.
constexpr u64 PhysicsHeapGrowth = 160;

// Queues the patches that grow the physics world's bodies by the areas' margins at percent,
// and its heap.
void QueuePhysicsWorld(u32 percent) {
    QueueBytes(PhysicsBodyCount,
               std::string(CountLoaded) + WordBytes(PhysicsBodies * percent / 100));
    const u64 heap = PhysicsHeapBytes + (PhysicsHeapGrowth << 20);
    QueueBytes(PhysicsHeapSize,
               WordBytes(static_cast<u32>(heap)) + WordBytes(static_cast<u32>(heap >> 32)));
}

// The menus' plates are meshes that bones stretch. Each frame's bone matrices come out of one
// pool: three blocks of MenuBoneBytes, one for each frame in flight. A mesh gets its matrices only
// while the most that any frame has taken fits a block, so after one frame that takes more the
// game draws every such mesh without bones until it closes. The System Menu takes 256 of a
// block's 288 matrices and the Graphics Settings page all 288; a message box over the page takes
// more. The pool's maker loads the three blocks' size, stores one block's size, and adds two words
// of the executable to the first block's address for the other two.
constexpr u64 MenuBoneBlocks = 0x0119f917;
constexpr std::string_view BlocksLoaded = "b9";
constexpr u64 MenuBoneBlock = 0x0119f928;
constexpr std::string_view BlockStored = "c74308";
constexpr u64 MenuBoneOffsets = 0x018963c0;
constexpr u32 MenuBoneBytes = 0x4800;
constexpr u32 MenuBoneGrowth = 4;

// Queues the patches that grow the pool's blocks to MenuBoneGrowth times their size.
void QueueMenuBones() {
    const u32 block = MenuBoneBytes * MenuBoneGrowth;
    QueueBytes(MenuBoneBlocks, std::string(BlocksLoaded) + WordBytes(block * 3));
    QueueBytes(MenuBoneBlock, std::string(BlockStored) + WordBytes(block));
    QueueBytes(MenuBoneOffsets,
               WordBytes(block) + WordBytes(0) + WordBytes(block * 2) + WordBytes(0));
}

// A gravity slide kick that hits scales the slide's velocity once, by a factor of the gravity
// style raised to the power of the game step times 30: at the PS4's 30 frames a second the power
// is 1 and the factor itself results. Lunar's factor is -0.3, the kick's rebound, and at any other
// frame rate its power is not a number: the game hangs in the sweeps that follow. With the call
// to powf skipped the factor scales the velocity as it is.
constexpr u64 SlideKickPower = 0x008be47e;
constexpr std::string_view CallSkipped = "0f1f440000";

// A photo is the middle 1024 x 1024 of a 1920 x 1080 frame: its mesh samples the frame between
// these columns and rows, and the game's test of a point in the photo takes the same ones. The
// viewfinder's window is that square stretched with the picture.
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

// The photo album shows the newest AlbumPhotos photos, 1000 in the game. Its list fetch takes the
// newest rows of a longer album, its slot loops number at most that many photos, and its slot
// loads stop at the last slot. Each instruction here ends with the word it compares or loads.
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

// Queues the patches that grow the album and let the camera shoot past its end.
void QueuePhotoAlbum() {
    for (const AlbumWord& word : AlbumWords) {
        QueueBytes(word.address,
                   std::string(word.opcode) + WordBytes(static_cast<u32>(word.value)));
    }
}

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

// Queues the patches that give the Game Data saves past the 19th their slots. SaveSlots hooks the
// save list's search to list the held slots, which the walk to a free slot then passes.
void QueueSaveSlots() {
    for (const SaveSlotBytes& patch : SaveSlotPatches) {
        QueueBytes(patch.address, std::string(patch.bytes));
    }
    QueueBytes(SaveListBytes, "b9" + WordBytes(SaveListBound * SaveNameBytes));
    QueueBytes(SaveListBoundPassed, "be" + WordBytes(SaveListBound));
    QueueBytes(NewSaveLimit, fmt::format("{:02x}", LastSaveSlot));
}

// Queues the patches that fit the photo to the largest square of the scene the stretched window
// holds: the window's height at wider aspects, its width at narrower ones. 16:9 keeps the game's.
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

} // namespace

std::vector<Extra> Extras() {
    std::vector<Extra> extras;
    pugi::xml_document doc;
    const std::string_view xml = GameCheck::PatchXml();
    if (!doc.load_buffer(xml.data(), xml.size())) {
        return extras;
    }
    for (const pugi::xml_node patch : doc.child("Patch").children("Metadata")) {
        const std::string_view name = patch.attribute("Name").value();
        if (IsFrameRatePatch(name) || IsResolutionPatch(patch.attribute("Category").value()) ||
            name == DlcPatch || name == LooseFilesPatch || name == GnfCheckPatch) {
            continue;
        }
        extras.push_back({std::string(name), patch.attribute("isEnabled").as_bool(),
                          patch.attribute("Parent").value()});
    }
    return extras;
}

bool IsEnabled(std::string_view name, std::string_view category, bool listed_on) {
    if (name == LooseFilesPatch) {
        return GameCheck::LooseFiles();
    }
    if (name == GnfCheckPatch) {
        return true;
    }
    const Settings::Game game = Settings::Get().game;
    if (IsFrameRatePatch(name)) {
        return name == FrameRatePatch(game.frame_rate);
    }
    // With an internal render size QueueWindowPicture makes the resolution patch.
    if (IsResolutionPatch(category)) {
        if (game.render_internal) {
            return false;
        }
        const Aspect& aspect = ChosenAspect(game.aspect);
        return category == aspect.category && IsChosenSize(name, aspect, game.render_size);
    }
    if (name == DlcPatch) {
        return game.dlc_entitlements;
    }
    if (name == DebugPrintPatch && (IsEnabled(EpisodeSelectPatch, {}, false) ||
                                    IsEnabled(EpisodeSelectGranularPatch, {}, false))) {
        return true;
    }
    const auto extra = game.extras.find(std::string(name));
    return extra != game.extras.end() ? extra->second : listed_on;
}

void ApplySettings() {
    const u32 fps = Settings::Get().game.frame_rate;
    // The game's own 30 frames run with the PS4's 60 Hz vblank.
    CoreSettings.SetVblankFrequency(FrameRatePatch(fps).empty() ? 60 : fps, true);
    const Settings::Graphics graphics = Settings::Get().graphics;
    const u32 margin = MarginPercent(graphics.far_environment_detail);
    if (margin < graphics.far_environment_detail) {
        LOG_WARNING(Loader,
                    "GR2port: the islands keep their detail to {}% of the game's range, not {}%: "
                    "at this picture the game's heap for meshes and textures holds no more",
                    margin, graphics.far_environment_detail);
    }
    // The heap's growth for the picture and the areas' margins comes out of direct memory too.
    const u32 heap_growth = VideoHeapGrowth(margin);
    const int dmem = ResolutionDmem() + static_cast<int>(heap_growth);
    if (dmem > CoreSettings.GetExtraDmemInMBytes()) {
        CoreSettings.SetExtraDmemInMBytes(dmem, true);
    }
    const int fmem = static_cast<int>(AreaFlexibleMegabytes(margin));
    if (fmem > CoreSettings.GetExtraFmemInMBytes()) {
        CoreSettings.SetExtraFmemInMBytes(fmem, true);
    }
    CoreSettings.SetConnectedToNetwork(true, true);
    CoreSettings.SetShadNetEnabled(true, true);
    CoreSettings.SetShadNetServer(std::string(ShadNetServer), true);
    CoreSettings.SetShadNetWebApiServer(std::string(ShadNetWebApiServer), true);
    CoreSettings.SetP2PPort(P2pPort, true);
    if (Settings::Get().game.render_internal) {
        QueueWindowPicture();
    }
    QueueAreaMargins(margin);
    QueueVideoHeap(heap_growth);
    QueueDetail(WorldDetailRow, WorldDetail, graphics.near_environment_detail);
    QueueLeafDetail(graphics.near_environment_detail);
    QueueDetail(CharacterDetailRow, CharacterDetail, graphics.character_detail);
    QueueObjectDistance(graphics.object_distance, margin);
    if (CrowdScale() > 1.0f) {
        QueueCrowdBuffers();
    }
    if (Settings::MoreItems(graphics)) {
        QueueFramePools();
    }
    // A margin above the file's takes more areas and their props into the world than the game's
    // bodies hold, so the world gets at least four times them.
    if (margin > 100) {
        QueuePhysicsWorld(std::max(margin, Settings::FourfoldDetail));
    }
    QueueMenuBones();
    QueueGameLimits();
    QueueBytes(ClothRecordsCompare, "3d" + WordBytes(ClothRecords - 1));
    QueueBytes(SlideKickPower, std::string(CallSkipped));
    QueuePhotoSquare(AspectRatio());
    QueuePhotoAlbum();
    QueueSaveSlots();
}

float AspectRatio() {
    if (Settings::Get().game.render_internal) {
        const Picture picture = OutputPicture();
        return static_cast<float>(picture.width) / static_cast<float>(picture.height);
    }
    return ChosenAspect(Settings::Get().game.aspect).ratio;
}

float CrowdScale() {
    const Settings::Graphics& graphics = Settings::Get().graphics;
    const float reach = PropProbeHalf + PropPadAt(graphics.object_distance,
                                                  MarginPercent(graphics.far_environment_detail));
    return std::clamp(reach / CrowdClip, 1.0f, CrowdScaleMost);
}

float AreaMarginScale() {
    const u32 percent = MarginPercent(Settings::Get().graphics.far_environment_detail);
    return static_cast<float>(std::max(percent, 100u)) / 100.0f;
}

bool FitsUi() {
    if (Settings::Get().game.render_internal) {
        return NearestAspect(OutputPicture()).fits_ui;
    }
    return ChosenAspect(Settings::Get().game.aspect).fits_ui;
}

std::array<float, 2> ScreenDrawingScale() {
    const RenderSize& drawn = ChosenSize(std::string(ScreenDrawingSize));
    if (Settings::Get().game.render_internal) {
        // The picture keeps its shape, scaled to the drawing size's lines.
        const Picture picture = OutputPicture();
        const float scale = static_cast<float>(drawn.lines) / static_cast<float>(picture.height);
        return scale > 1.0f ? std::array{scale, scale} : std::array{1.0f, 1.0f};
    }
    const RenderSize& chosen = ChosenSize(Settings::Get().game.render_size);
    if (chosen.lines >= drawn.lines) {
        return {1.0f, 1.0f};
    }
    return {static_cast<float>(drawn.columns) / static_cast<float>(chosen.columns),
            static_cast<float>(drawn.lines) / static_cast<float>(chosen.lines)};
}

bool HalloweenItems() {
    return Settings::Get().game.halloween_items;
}

Picture ChosenPicture() {
    const Settings::Game game = Settings::Get().game;
    return game.render_internal ? OutputPicture() : PictureOf(game.aspect, game.render_size);
}

Picture OutputPicture() {
    const Settings::Display& display = Settings::Get().display;
    bool desktop = display.automatic_size || (display.fullscreen && !display.exclusive);
#ifdef __ANDROID__
    desktop = true;
#endif
    if (desktop) {
        const Window::Size size = Window::DesktopSize(display);
        // A phone held upright still shows the game across.
        if (size.width != 0 && size.height != 0) {
            return {std::max(size.width, size.height), std::min(size.width, size.height)};
        }
    }
    return {std::max(display.width, 1u), std::max(display.height, 1u)};
}

Picture PictureOf(const std::string& aspect_name, const std::string& render_size) {
    const Aspect& aspect = ChosenAspect(aspect_name);
    pugi::xml_document doc;
    const std::string_view xml = GameCheck::PatchXml();
    if (doc.load_buffer(xml.data(), xml.size())) {
        for (const pugi::xml_node patch : doc.child("Patch").children("Metadata")) {
            const std::string_view category = patch.attribute("Category").value();
            const std::string_view name = patch.attribute("Name").value();
            if (!IsResolutionPatch(category) || category != aspect.category ||
                !IsChosenSize(name, aspect, render_size)) {
                continue;
            }
            if (const std::optional<Picture> picture = PictureOfName(name)) {
                return *picture;
            }
        }
    }
    return Picture{1920, 1080};
}

u32 InternalLines() {
    return ChosenSize(Settings::Get().game.render_size).lines;
}

} // namespace Gr2Port::GamePatches
