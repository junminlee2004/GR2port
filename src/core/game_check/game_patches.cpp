// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <vector>
#include <fmt/format.h>
#include <pugixml.hpp>

#include "common/logging/log.h"
#include "core/core_settings.h"
#include "core/game_check/engine_patches.h"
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
// picture's, the smallest one with as many pixels, else the largest.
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

// The game's level of detail distances in metres, Level0 to Level7 of each row: a model at or past
// Level i draws its meshes of level i + 1. The world's models take the first row, the characters'
// the second, whose Level3 to Level7 no distance reaches.
constexpr u64 WorldDetailRow = 0x018af120;
constexpr u64 CharacterDetailRow = 0x018af140;
constexpr std::array WorldDetail{0.0f, 35.0f, 55.0f, 80.0f, 110.0f, 145.0f, 185.0f, 230.0f};
constexpr std::array CharacterDetail{0.0f, 15.0f, 25.0f};

// Plants whose leaves grow from curves (drawn by 0x13f9530): twigs show up to LeafTwigs metres from
// the eye, bends leave a leaf over LeafBends, and leaves a branch over LeafCount. The executable
// holds LeafTwigs squared, and each range's negated start and the inverse of its length.
constexpr u64 LeafTwigsSquare = 0x018c4e7c;
constexpr u64 LeafBendsStart = 0x018c4e8c;
constexpr u64 LeafBendsInverse = 0x018c4e90;
constexpr u64 LeafCountStart = 0x018c4e98;
constexpr u64 LeafCountInverse = 0x018c4e9c;
constexpr float LeafTwigs = 30.0f;
constexpr std::array LeafBends{10.0f, 40.0f};
constexpr std::array LeafCount{50.0f, 150.0f};

// An area shows its detailed models while the player is in its box grown by a margin. Nine floats:
// for enter, dummyonly and root each the box's scale, the margin in metres and Hekseville's. The
// game stores lua/area/areaAttrs.evd's values over them, three 8-byte instructions for each kind.
constexpr u64 AreaMargins = 0x01c80a70;
constexpr std::array<u64, 3> AreaMarginStores{0x0098284e, 0x00982881, 0x009828a5};
constexpr std::array AreaMarginsOfFile{1.0f,  80.0f, 50.0f,  1.0f,  100.0f,
                                       70.0f, 1.0f,  130.0f, 110.0f};
constexpr std::string_view ThreeStoresSkipped = "0f1f8400000000000f1f8400000000000f1f840000000000";
// The megabytes of the game's heap for meshes and textures that each percent of margin above
// 100 may fill.
constexpr u32 AreaHeapMegabytesPerPercent = 5;
// Areas also fill the heap "User FragmentationFactor Malloc", and a full one hands the game's
// vectors (FUN_017deff0) a null pointer. The heap takes all but 168 MiB of the flexible memory free
// at the start (FUN_00866ff0), so each percent of margin above 100 adds these megabytes.
constexpr u32 AreaFlexibleMegabytesPerPercent = 1;

// A model with far culling on fades out once its centre is farther from the eye than FarCullRadii
// times its box's radius. The executable holds the square of FarCullRadii.
constexpr u64 FarCullSquare = 0x018c567c;
constexpr float FarCullRadii = 120.0f;

// A prop (bench, table, chair, box, barrel or parasol) is in the frame only while the player's
// probe, PropProbeHalf on each side, meets its box grown by PropPad: one float for its first box
// (FUN_015f79e0) and one for its box after a move (FUN_015ff7a0).
constexpr u64 PropPadAtStart = 0x018c74d4;
constexpr u64 PropPadOnMove = 0x018c7538;
constexpr float PropPad = 30.0f;
constexpr float PropProbeHalf = 10.0f;
// An area hides a whole 60 m cell of props and trees while the probe misses the cell's box grown by
// this pad, PropPad in the game: four floats, one for each lane of the vector FUN_0101c7a0 adds.
constexpr u64 PropCellPad = 0x0188b920;
// A prop the player can grab gets its collision PropGrabLead past the probe and half its size:
// a shorter pad would leave it colliding but not drawn.
constexpr float PropGrabLead = 10.0f;
// Hekseville's enter margin, the smallest. An area past its margin takes its props down at once, so
// the pad grows only as far as this margin does and props leave by their own fade first.
constexpr float SmallestAreaMargin = 50.0f;
// An area makes its props once the player is within its parent's box grown by the event margin
// (FUN_0099b450), 40 m in Hekseville and 50 m elsewhere. FUN_00982340 stores the file's two values
// over these floats, with one eight-byte instruction each.
constexpr u64 EventMargins = 0x01c80a60;
constexpr std::array<u64, 2> EventMarginStores{0x009828ee, 0x009828f6};
constexpr std::array EventMarginsOfFile{40.0f, 50.0f};
constexpr std::string_view StoreSkipped = "0f1f840000000000";

// The game draws its crowd within CrowdClip metres of the eye (cameraClip in mob_value.evd). It
// reaches at most CrowdScaleMost times as far: collectPawnIdsByVolume (FUN_010bf4f0) keeps the ids
// of the people in a box in a stack array of 256 without a bound check.
constexpr float CrowdClip = 80.0f;
constexpr float CrowdScaleMost = 2.0f;

// A larger crowd fills more of two per-frame buffers without a bound check: the crowd's two frame
// arenas, and each view's pool of skinning palettes, whose size is passed and stored apart.
constexpr std::array<u64, 2> CrowdArenas{0x0085656f, 0x008565c3};
constexpr u32 CrowdArenaBytes = 0x40000;
constexpr u64 PalettesSizePassed = 0x0141d80c;
constexpr u64 PalettesSizeStored = 0x0141d827;
constexpr u32 PalettesBytes = 0x100000;
constexpr u32 CrowdBufferGrowth = 4;

// A field of the resolution patches' lines that holds the picture's size: the line's address, the
// field's offset in it, its form and the part of the size. The other bytes are always the same.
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
// or four. Those of four are the menus' cameras, which the patches narrower than 16:9 leave alone.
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

// Above 100 percent, keeps the plants' leaves whole to percent of the game's distances. Below, the
// game's own already thin the leaves close by.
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

// Above 100 percent, grows the areas' margins to percent of the file's: skips the game's stores of
// the file's values and writes the grown ones in their place.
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

// The size of VideoShared, the heap of the game's meshes and textures; when it is full the game
// copies a model into a null pointer. It lies at 0x500000000, below the threads' stacks, which go
// down from 0x7efff8000: VideoHeapMost leaves them 768 MiB.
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

// The shipped heap holds the game at 1080p. Each million pixels more takes 124 MB of it for the
// game's render targets.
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
    if (name == DebugPrintPatch &&
        (IsEnabled(EpisodeSelectPatch) || IsEnabled(EpisodeSelectGranularPatch))) {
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
    QueueClothRecords();
    QueueSlideKick();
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
