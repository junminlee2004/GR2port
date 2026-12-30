// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "common/types.h"

// Which of the built-in Gravity Rush 2 patches apply. The launcher's settings decide for every
// patch, whatever the patch file's isEnabled flags say.
namespace Gr2Port::GamePatches {

struct FrameRate {
    u32 fps;
    /// The patch for this rate, empty for the game's own 30.
    std::string_view patch;
};

/// Each rate's patch runs with the vblank at that rate.
inline constexpr std::array FrameRates{
    FrameRate{15, "15fps v6.0 test (READ NOTES)"},
    FrameRate{20, "20fps v6.0 test (READ NOTES)"},
    FrameRate{30, ""},
    FrameRate{40, "40fps v6.0 test (READ NOTES)"},
    FrameRate{60, "60fps v6.0 test (READ NOTES)"},
    FrameRate{90, "90fps v6.0 test (READ NOTES)"},
    FrameRate{120, "120fps v6.0 test (READ NOTES)"},
    FrameRate{144, "144fps v6.0 test (READ NOTES)"},
    FrameRate{165, "165fps v6.0 test (READ NOTES)"},
    FrameRate{240, "240fps v6.0 test (READ NOTES)"},
    FrameRate{360, "360fps v6.0 test (READ NOTES)"},
};

/// The index of the PS4's 30 FPS in FrameRates, which a rate outside the list shows as.
inline constexpr int Ps4FrameRate = 2;
static_assert(FrameRates[Ps4FrameRate].fps == 30);

struct Aspect {
    std::string_view name;
    /// The category of the aspect's resolution patches, one for each render size but the game's
    /// own 16:9 1080p.
    std::string_view category;
    float ratio;
    /// Whether the game's screen drawing keeps its 16:9 shape in the middle of the screen, with the
    /// layers that reach the edges still reaching them; otherwise it stretches.
    bool fits_ui;
};

inline constexpr std::array Aspects{
    Aspect{"16:9", "Resolution/No upscaling/16:9", 16.0f / 9.0f, false},
    Aspect{"4:3", "Resolution/No upscaling/4:3", 4.0f / 3.0f, true},
    Aspect{"7:5", "Resolution/No upscaling/7:5", 7.0f / 5.0f, true},
    Aspect{"3:2", "Resolution/No upscaling/3:2", 3.0f / 2.0f, true},
    Aspect{"16:10", "Resolution/No upscaling/16:10", 16.0f / 10.0f, true},
    Aspect{"18:9", "Resolution/No upscaling/18:9", 18.0f / 9.0f, true},
    Aspect{"21:10", "Resolution/No upscaling/Ultrawide 21:10", 21.0f / 10.0f, true},
    Aspect{"19:9", "Resolution/No upscaling/19:9", 19.0f / 9.0f, true},
    Aspect{"19.5:9", "Resolution/No upscaling/19.5:9", 19.5f / 9.0f, true},
    Aspect{"20:9", "Resolution/No upscaling/20:9", 20.0f / 9.0f, true},
    Aspect{"21:9", "Resolution/No upscaling/Ultrawide 21:9", 7.0f / 3.0f, true},
    Aspect{"2.39:1", "Resolution/No upscaling/Ultrawide 2.39:1", 2.39f, true},
    Aspect{"32:10", "Resolution/No upscaling/Super ultrawide 32:10", 32.0f / 10.0f, true},
    Aspect{"32:9", "Resolution/No upscaling/Super ultrawide 32:9", 32.0f / 9.0f, true},
};

struct RenderSize {
    std::string_view name;
    /// The height of the size's patches for 16:9 and the wider aspects.
    u32 lines;
    /// The width of the size's 16:9 patch, which the narrower aspects' patches keep.
    u32 columns;
};

inline constexpr std::array RenderSizes{
    RenderSize{"360p", 360, 640},    RenderSize{"408p", 408, 728},
    RenderSize{"480p", 480, 856},    RenderSize{"544p", 544, 968},
    RenderSize{"720p", 720, 1280},   RenderSize{"900p", 900, 1600},
    RenderSize{"1080p", 1080, 1920}, RenderSize{"1440p", 1440, 2560},
    RenderSize{"1800p", 1800, 3200}, RenderSize{"4K", 2160, 3840},
    RenderSize{"5K", 2880, 5120},    RenderSize{"8K", 4320, 7680},
};

/// The place of a frame rate, an aspect or a render size in its table. A frame rate the table
/// lacks gives the PS4's 30 FPS, an aspect the first, a render size the game's own 1080p.
inline int FrameRateChoice(u32 fps) {
    const auto rate = std::ranges::find(FrameRates, fps, &FrameRate::fps);
    return rate != FrameRates.end() ? static_cast<int>(rate - FrameRates.begin()) : Ps4FrameRate;
}
inline int AspectChoice(std::string_view name) {
    const auto aspect = std::ranges::find(Aspects, name, &Aspect::name);
    return aspect != Aspects.end() ? static_cast<int>(aspect - Aspects.begin()) : 0;
}
inline int RenderSizeChoice(std::string_view name) {
    const auto size = std::ranges::find(RenderSizes, name, &RenderSize::name);
    const auto own_size =
        std::ranges::find(RenderSizes, std::string_view{"1080p"}, &RenderSize::name);
    return static_cast<int>((size != RenderSizes.end() ? size : own_size) - RenderSizes.begin());
}

/// GR2 online is always on, with these servers, whatever the config files say.
inline constexpr std::string_view ShadNetServer = "srv.shadps4.net:31313";
inline constexpr std::string_view ShadNetWebApiServer = "http://srv.shadps4.net:31315";
inline constexpr int P2pPort = 3658;
/// The game's own server.
inline constexpr std::string_view GameServerHost = "45.76.253.42";
inline constexpr std::string_view ShadNetSignUp = "https://shadps4.net/shadnet/register/";
inline constexpr std::string_view ShadNetTrophies = "https://shadnet.shadps4.net/#/trophies";

inline constexpr std::string_view DlcPatch = "Unlock All DLC";
inline constexpr std::string_view LooseFilesPatch =
    "Boot with loose files exclusively (READ NOTES)";
/// Applies for everyone: the texture-descriptor guard against the game's random crash.
inline constexpr std::string_view GnfCheckPatch = "30 fps Crash fix (GNF readiness check)";
/// Starts the game at its debug episode select with every episode open (EpisodeSelect::WrapArgs),
/// and turns on DebugPrintPatch, which draws the select's text.
inline constexpr std::string_view EpisodeSelectPatch = "Episode Select (All Complete)";
/// Starts the game at its debug select of every episode's parts in place of EpisodeSelectPatch's
/// select, and turns on DebugPrintPatch.
inline constexpr std::string_view EpisodeSelectGranularPatch = "Episode Select (Granular)";
inline constexpr std::string_view DebugPrintPatch = "Print+DebugPrint Fixes";
/// Starts each challenge at "Start", without the 3-2-1 before it (ScriptTimers).
inline constexpr std::string_view SkipCountdownPatch = "Skip Challenge Countdown";

/// The game's slots: 0 the auto save, 1 to 19 Game Data, 20 its settings, 21 asks for the newest
/// save. Game Data past the 19th takes FirstExtraSaveSlot to LastSaveSlot, 99 saves in all.
inline constexpr std::array<u32, 2> HeldSaveSlots{20, 21};
inline constexpr u32 FirstExtraSaveSlot = 22;
inline constexpr u32 LastSaveSlot = 101;
/// The save list's search lists the saves in the slots below this.
inline constexpr u32 SaveListBound = LastSaveSlot + 1;
/// The byte that holds the last slot the save list offers a new save in, and the game's own.
inline constexpr u64 NewSaveLimit = 0x0086979f;
inline constexpr u8 GameNewSaveLimit = 19;

struct Extra {
    std::string name;
    /// The patch file's own flag.
    bool listed_on;
    /// The patch whose switch this one's sits under (its Parent attribute), which does all this one
    /// does: on, it shows this one on. Empty for a switch of the list's own.
    std::string parent;
};

/// The patches the Cheats & extras tab lists, in the patch file's order: all but the frame rate,
/// resolution, DLC, loose-files and GNF check patches.
std::vector<Extra> Extras();

/// Whether the built-in patch named name, of category category, applies. listed_on is its flag in
/// the patch file.
bool IsEnabled(std::string_view name, std::string_view category = {}, bool listed_on = false);

/// After the game's own settings load: sets the vblank, the extra memory and GR2 online for the
/// chosen settings, and queues the patches GR2port makes itself.
void ApplySettings();

/// The chosen aspect's width over height.
float AspectRatio();

/// How far the game's crowd reaches, as a share of its own 80 m from the eye: as far as the props
/// people sit at, and never less than the game's own.
float CrowdScale();

/// How many times the game's own the margins are within which an area shows its detailed models.
float AreaMarginScale();

/// Whether the chosen aspect keeps the game's screen drawing at its 16:9 shape.
bool FitsUi();

/// The render size whose picture the game's screen drawing is drawn at for the smaller render
/// sizes, where text is hard to read.
inline constexpr std::string_view ScreenDrawingSize = "720p";

/// How many times wider and taller than the game's picture its screen drawing is drawn: up to
/// ScreenDrawingSize for a smaller render size, otherwise 1 and 1.
std::array<float, 2> ScreenDrawingScale();

/// Whether the Halloween photo items mod pack is on.
bool HalloweenItems();

struct Picture {
    u32 width;
    u32 height;
};

/// The picture the game draws at the chosen settings: the size the chosen resolution patch names
/// ("Resolution 2560x1440 ..."), or the game's own 1920 x 1080 when none applies.
Picture ChosenPicture();

/// The window's size in pixels, the game's picture with an internal render size: the monitor's
/// desktop mode where the window takes it, else the display settings' width x height.
Picture OutputPicture();

/// The picture the game draws at the aspect and render size named, as ChosenPicture.
Picture PictureOf(const std::string& aspect, const std::string& render_size);

/// The height the scene draws at with an internal render size: the chosen render size's lines.
u32 InternalLines();

} // namespace Gr2Port::GamePatches
