// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <nlohmann/json_fwd.hpp>

#include "common/arch.h"
#include "common/types.h"

// GR2port's own settings: how the renderer's window shows and which built-in patches apply. They
// are the GR2port section of the user folder's config.json.
namespace Gr2Port::Settings {

enum class VSync : u32 {
    Off,
    DoubleBuffered,
    TripleBuffered,
};

struct Point {
    s32 x;
    s32 y;
};

/// The GPU Crash Catcher: Lite marks each call; Max also sends each draw of a multi-draw apart and
/// keeps each call's state for the report, at a cost in frame time.
enum class CrashCatcher : u32 {
    Off,
    Lite,
    Max,
};

/// Dynamic Resolution: the frame rate whose frame time it keeps the GPU's time within, by drawing
/// the scene smaller while the GPU takes longer, down to DynamicResolutionLeast of its size.
enum class DynamicResolution : u32 {
    Off,
    Fps30,
    Fps60,
    Fps120,
    Fps144,
};

/// The smallest share of the scene's full width and height Dynamic Resolution draws at.
inline constexpr float DynamicResolutionLeast = 1.0f / 3.0f;

struct Display {
    bool fullscreen{false};
    /// With fullscreen, switches the monitor to width x height at refresh_rate.
    bool exclusive{false};
    /// A point on the chosen monitor in desktop pixels, or none for the primary monitor.
    std::optional<Point> monitor;
    /// If automatic_size is true, the window's size, or the display mode in exclusive fullscreen,
    /// is the monitor's desktop mode at each start (Window::WantedSize); otherwise width x height.
    bool automatic_size{true};
    u32 width{1280};
    u32 height{720};
    /// In Hz, 0 for the monitor's current rate.
    u32 refresh_rate{0};
    VSync vsync{VSync::Off};
    /// HDR10 output while the window's display shows HDR, which on Windows the game turns on and
    /// off. The nits of the highlights and of the game's white, 0 for Automatic: the display's own
    /// values where it tells them, else HdrPeakFallback and HdrPaperWhiteFallback.
    bool hdr{false};
    u32 hdr_peak_nits{0};
    u32 hdr_paper_white_nits{0};
    /// The finished picture's contrast and colour saturation in percent, 100 as the game made it.
    /// Photos and screenshots keep the game's own picture.
    u32 contrast{100};
    u32 saturation{100};
    /// The next start traces the GPU and watches it, the renderer and the game for a stop, for
    /// the log (Gr2Port::Catcher).
    CrashCatcher gpu_crash_catcher{CrashCatcher::Off};
    /// The next start draws with the experimental speedups (Speedups()), made for Android's GPUs.
#ifdef __ANDROID__
    bool experimental_speedups{true};
#else
    bool experimental_speedups{false};
#endif
};

struct Game {
    /// Frames per second: 30 is the game's own rate, the others apply that frame rate's patch.
    u32 frame_rate{30};
    /// "16:9", the game's own shape, or the aspect of the patch that reshapes the picture.
    std::string aspect{"16:9"};
    /// The size the game renders at, a GamePatches::RenderSizes name; "1080p" is the game's own.
    std::string render_size{"1080p"};
    /// If render_internal is true, the game's picture takes the window's size
    /// (GamePatches::OutputPicture) and render_size is the size the scene draws at.
    bool render_internal{false};
    /// The frame rate Dynamic Resolution keeps the GPU's time within (DynamicResolutionOn).
    DynamicResolution dynamic_resolution{DynamicResolution::Off};
    bool dlc_entitlements{true};
    /// The Halloween photo items mod pack.
    bool halloween_items{true};
    /// If screenshot_popup is true, a screenshot shows a notice with its picture and its path.
    bool screenshot_popup{true};
    /// The volume of the alert that sounds while Kat's gravity energy is low, as the Sound page's
    /// slider holds it: 0 is silent, 50 the game's own, 100 twice the game's.
    u32 low_energy_alert{50};
    /// Extras the player turned on or off, by patch name; the others keep the patch file's flag.
    std::map<std::string, bool> extras;
};

/// Whether the player can choose Dynamic Resolution: an internal resolution sets the scene's size
/// itself.
inline bool DynamicResolutionAvailable(const Game& game) {
    return !game.render_internal;
}

/// Whether the scene's size follows the GPU's time.
inline bool DynamicResolutionOn(const Game& game) {
    return DynamicResolutionAvailable(game) && game.dynamic_resolution != DynamicResolution::Off;
}

/// Whether Upscaler Quality sets the scene's size: an internal resolution and Dynamic Resolution
/// set it in its place.
inline bool UpscaleQualityAvailable(const Game& game) {
    return !game.render_internal && !DynamicResolutionOn(game);
}

/// Mouse look speeds, in percent of the base speed: on foot and while shifting gravity, each
/// horizontal and vertical.
struct Mouse {
    u32 foot_horizontal{100};
    u32 foot_vertical{100};
    u32 shift_horizontal{100};
    u32 shift_vertical{100};
    /// Button prompts: "auto" shows the connected pad's, or without a pad the keyboard's, or on
    /// Android the touchscreen's with the on screen controls on; "playstation", "xbox", "switch",
    /// "steamdeck", "steamcontroller", "keyboard" and "touchscreen" always show those.
    std::string prompts{"auto"};
    /// The control type of the game's Controls option as the game last used it, 0 to 4 for Type A
    /// to Type E. The keyboard prompts label the buttons for it.
    u32 control_type{0};
    /// The camera's turn speed in the Normal style's Special Attack flight and in Panther Mode, in
    /// percent of the game's own, at most 200. The game's Camera Sensitivity leaves both alone.
    u32 special_attack_camera{100};
    u32 panther_camera{100};
    /// The game's Camera Sensitivity (right stick, mouse) and Motion Sensitivity (motion sensor),
    /// in percent of the game's default: 0 to 200 in steps of 2, the 101 places of its sliders.
    u32 camera_sensitivity{100};
    u32 motion_sensitivity{100};
    /// Whether leaning the pad to a side steers a Gravity Slide, as the left stick does.
    bool slide_motion{false};
    /// The scale of the mouse's movement in percent, MouseDpiLow to MouseDpiHigh, before the camera
    /// sensitivities and before the stick and the gyro that the mouse drives.
    u32 dpi{100};
};

inline constexpr u32 MouseDpiLow = 25;
inline constexpr u32 MouseDpiHigh = 400;

/// Android's on screen controls: a PlayStation pad drawn over the game, which the touchscreen
/// plays. A touch outside its buttons stays a touch of the touchpad.
struct OnScreen {
    bool on{true};
    /// The size of every control, in percent of its own size: OnScreenSizeLow to OnScreenSizeHigh.
    u32 size{100};
    /// How opaque the controls are, in percent: OnScreenOpacityLow to 100.
    u32 opacity{50};
    /// The seconds without a touch after which the controls hide, at most OnScreenHideHigh; 0 keeps
    /// them shown. A touch shows them again.
    u32 hide_after{10};
    /// Where the player put the controls: each one's name, its centre in ten thousandths of the
    /// screen's width and height and its size in percent, then "off" for a control that is off.
    /// Empty for the default layout.
    std::string layout;
};

inline constexpr u32 OnScreenSizeLow = 50;
inline constexpr u32 OnScreenSizeHigh = 200;
inline constexpr u32 OnScreenOpacityLow = 10;
inline constexpr u32 OnScreenHideHigh = 60;

inline constexpr u32 ProxyPortDefault = 1080;
/// The most characters the launcher's fields take. SOCKS5 carries a username and a password in at
/// most 255 bytes each, and a proxy set with a longer one makes no connection.
inline constexpr size_t ProxyHostLongest = 255;
inline constexpr size_t ProxyAccountLongest = 255;

/// The SOCKS5 proxy online play connects through: the shadNet session and the requests to the
/// game's server. Without a host both connect directly.
struct Proxy {
    std::string host;
    /// 1 to 65535.
    u32 port{ProxyPortDefault};
    /// The account for a proxy that asks for one. Without a username none is offered.
    std::string username;
    std::string password;
};

/// Whether online play connects through the proxy.
inline bool ProxyOn(const Proxy& proxy) {
    return !proxy.host.empty();
}

/// A pass's quality: Original draws it as the game does, the lower ones cost less. Only the shadows
/// offer Max and High, finer than the game, and Lowest, Low with a coarser last cascade.
enum class Quality : u32 {
    Original,
    Medium,
    Low,
    Off,
    Max,
    High,
    Lowest,
};

/// The world's lines and the characters' contours: none, the game's, or the stronger comic look of
/// its alpha builds, which also outlines silhouettes and creases at any distance.
enum class Outlines : u32 {
    Off,
    Original,
    Comic,
};

/// The upscaler. With one on, the scene draws at the render size over the quality's ratio and the
/// upscaler fills the render size.
enum class Upscaler : u32 {
    Off,
    Fsr3,
    Fsr4,
    Dlss,
    Xess,
    Sgsr2,
    Fsr1,
};

/// Whether the upscaler replaces the game's antialiasing. FSR 1 scales up the antialiased picture.
constexpr bool ReplacesAntialiasing(Upscaler upscaler) {
    return upscaler != Upscaler::Off && upscaler != Upscaler::Fsr1;
}

/// How the game's frames keep their latency low. Each starts its frame at the vblank before the
/// game reads the pad; Reflex and Anti-Lag 2 add their drivers' sleep there, and Universal delays
/// the start by the time the last frames waited for the game's draw thread.
enum class LowLatency : u32 {
    Off,
    Reflex,
    AntiLag2,
    Universal,
};

/// What makes frame generation's frames: Motion Warp, which moves each frame on by its motion for
/// the frame after it, or FSR 3.1, which makes the frame between each two. FSR 3.1.6 takes
/// derivatives in compute shaders; where the device lacks them, FSR 3.1.4 runs.
enum class FrameGenerationVersion : u32 {
    MotionWarp,
    Fsr314,
    Fsr316,
};

/// Whether this build offers an upscaler. The macOS and ARM builds leave out FSR 4, whose compute
/// shaders take derivatives their GPUs' drivers lack, and DLSS, whose NGX NVIDIA ships for x86-64
/// only. Android has SGSR 2 in place of FSR 3.1.
constexpr bool Offered([[maybe_unused]] Upscaler upscaler) {
#if defined(__ANDROID__)
    return upscaler != Upscaler::Fsr4 && upscaler != Upscaler::Dlss && upscaler != Upscaler::Fsr3;
#elif defined(__APPLE__) || defined(ARCH_ARM64)
    return upscaler != Upscaler::Fsr4 && upscaler != Upscaler::Dlss;
#else
    return true;
#endif
}

/// The upscaler a setting of one this build does not offer reads as.
#ifdef __ANDROID__
inline constexpr Upscaler OfferedFallback = Upscaler::Sgsr2;
#else
inline constexpr Upscaler OfferedFallback = Upscaler::Fsr3;
#endif

/// Whether this build offers a frame generation version. The macOS build leaves out FSR 3.1.6,
/// whose compute shaders take derivatives. The Android build offers Motion Warp alone.
constexpr bool Offered([[maybe_unused]] FrameGenerationVersion version) {
#if defined(__ANDROID__)
    return version == FrameGenerationVersion::MotionWarp;
#elif defined(__APPLE__)
    return version != FrameGenerationVersion::Fsr316;
#else
    return true;
#endif
}

/// The upscaler's ratio of output to scene size: Native 1, Quality 1.5, Balanced 1.7, Performance
/// 2, Ultra Performance 3.
enum class UpscaleQuality : u32 {
    Native,
    Quality,
    Balanced,
    Performance,
    UltraPerformance,
};

/// The scene's width and height over the output's for the quality.
constexpr float UpscaleRatio(UpscaleQuality quality) {
    constexpr float Ratios[] = {1.0f, 1.5f, 1.7f, 2.0f, 3.0f};
    return Ratios[static_cast<u32>(quality)];
}

/// The scene's size along a side of output pixels at ratio (UpscaleRatio): the output over the
/// ratio, rounded up if round_up is true, as XeSS takes it, else to the nearest, and at least 1.
inline u32 SceneSize(u32 output, float ratio, bool round_up) {
    const float exact = static_cast<float>(output) / ratio;
    return std::max(1u, static_cast<u32>(round_up ? std::ceil(exact) : std::round(exact)));
}

/// The index of value in values, or fallback when it is none of them.
template <typename Value, size_t Count>
int IndexOf(const std::array<Value, Count>& values, Value value, int fallback) {
    const auto found = std::ranges::find(values, value);
    return found != values.end() ? static_cast<int>(found - values.begin()) : fallback;
}

/// A size in MB as GB with at most one decimal.
inline std::string Gigabytes(u64 megabytes) {
    const u64 tenths = (megabytes * 10 + 512) / 1024;
    std::string text = std::to_string(tenths / 10);
    if (tenths % 10 != 0) {
        text += "." + std::to_string(tenths % 10);
    }
    return text + " GB";
}

/// The choices of Graphics::near_environment_detail, character_detail and object_distance, from
/// the finest.
inline constexpr std::array<u32, 7> DetailLevels{400, 200, 150, 100, 75, 50, 25};
/// The choices of Graphics::far_environment_detail: the game's own range last, longer ones before.
inline constexpr std::array<u32, 4> FarDetailLevels{400, 200, 150, 100};
/// The choices of the shadows, the ambient occlusion and the motion blur, the anisotropic filtering
/// levels and the texture streaming budgets in MB, in the order the launchers and the in-game menu
/// list them. A budget of at least the GPU's memory keeps within the driver's budget, as Auto does.
inline constexpr std::array<Quality, 7> ShadowQualities{
    Quality::Max, Quality::High,   Quality::Original, Quality::Medium,
    Quality::Low, Quality::Lowest, Quality::Off};
inline constexpr std::array<Quality, 3> OcclusionQualities{Quality::Original, Quality::Medium,
                                                           Quality::Off};
inline constexpr std::array<Quality, 3> MotionBlurQualities{Quality::Original, Quality::Low,
                                                            Quality::Off};
inline constexpr std::array<u32, 5> AnisotropyLevels{0, 2, 4, 8, 16};
inline constexpr std::array<u32, 13> TextureStreamingSizes{
    1024, 1536, 2048, 3072, 4096, 6144, 8192, 10240, 11264, 12288, 16384, 24576, 32768};
/// Four times the game's distances: from there the game's frame holds several times the items.
inline constexpr u32 FourfoldDetail = 400;
/// The choices of Graphics::shadow_distance, from the nearest.
inline constexpr std::array<u32, 6> ShadowDistanceLevels{50, 75, 100, 125, 150, 200};
/// The choices of Graphics::field_of_view, from the narrowest.
inline constexpr std::array<u32, 15> FieldOfViewLevels{80,  85,  90,  95,  100, 105, 110, 115,
                                                       120, 125, 130, 135, 140, 145, 150};
/// The choices of Graphics::upscale_sharpening, from none, UpscaleSharpeningStep apart.
inline constexpr u32 UpscaleSharpeningStep = 5;
inline constexpr std::array<u32, 21> UpscaleSharpeningLevels{
    0, 5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100};
/// The choices of Graphics::screen_shake, from none.
inline constexpr std::array<u32, 11> ScreenShakeLevels{0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
/// The choices of Display::hdr_peak_nits and hdr_paper_white_nits: Automatic, 0, then from low to
/// high nits, step apart.
struct NitLevels {
    u32 low;
    u32 high;
    u32 step;

    /// How many choices there are.
    constexpr int Count() const {
        return 2 + static_cast<int>((high - low) / step);
    }
    /// The choice of nits, the nearest.
    constexpr int Choice(u32 nits) const {
        return nits == 0
                   ? 0
                   : 1 + static_cast<int>((std::clamp(nits, low, high) - low + step / 2) / step);
    }
    /// The nits of a choice.
    constexpr u32 Nits(int choice) const {
        return choice <= 0 ? 0 : low + static_cast<u32>(choice - 1) * step;
    }
};
inline constexpr NitLevels HdrPeakLevels{200, 4000, 50};
inline constexpr NitLevels HdrPaperWhiteLevels{80, 500, 10};
/// Automatic's nits where the display tells none.
inline constexpr u32 HdrPeakFallback = 1000;
inline constexpr u32 HdrPaperWhiteFallback = 200;
/// The choices of Display::contrast and saturation: from low to high percent, step apart.
struct PercentLevels {
    u32 low;
    u32 high;
    u32 step;

    /// How many choices there are.
    constexpr int Count() const {
        return 1 + static_cast<int>((high - low) / step);
    }
    /// The choice of percent.
    constexpr int Choice(u32 percent) const {
        return static_cast<int>((percent - low) / step);
    }
    /// The percent of a choice.
    constexpr u32 Percent(int choice) const {
        return low + static_cast<u32>(choice) * step;
    }
};
inline constexpr PercentLevels ContrastLevels{50, 150, 5};
inline constexpr PercentLevels SaturationLevels{0, 200, 5};

/// What the renderer draws and how finely. A preset sets them all; "custom" is any other mix.
struct Graphics {
    std::string preset{"ps4"};
    /// The sun's three shadow maps, in texels a side: Max and High 4096, 4096, 8192; Original 2048,
    /// 2048, 4096; Medium 2048 each; Low 1024, 1024, 2048. Medium keeps three quarters of the
    /// casting distances and Low half. Max lets a small object cast four times as far.
    Quality shadows{Quality::Original};
    /// How far the sun's shadows reach, in percent of the game's distances (ShadowDistanceLevels).
    /// Above 100 the far shadow map's end moves too and the frame holds more casters, for which
    /// GamePatches gives the game room. It takes effect at the next start.
    u32 shadow_distance{100};
    /// The fog's grid of cells: Original 160 x 90 x 128, Medium 120 x 68 x 96, Low 80 x 45 x 64.
    Quality fog{Quality::Original};
    /// Ambient occlusion: Original at the scene's size, Medium at half its size, or Off.
    Quality ambient_occlusion{Quality::Original};
    /// Motion blur: Original with the game's samples, Low with fewer, or Off. With an upscaler on,
    /// Original blurs as Low.
    Quality motion_blur{Quality::Original};
    bool antialiasing{true};
    bool bloom{true};
    /// The world's lines and the characters' contours, the comic look's outlines.
    Outlines outlines{Outlines::Original};
    /// The world's decals: dirt, markings and posters.
    bool decals{true};
    /// Glass bends the scene behind it; without, it draws over it unbent. Water and effects bend it
    /// either way.
    bool glass_refraction{true};
    /// The volumetric fog's shafts of light from the sun's shadow.
    bool fog_shadows{true};
    /// Particles and effects draw at half the scene's size and blend into it.
    bool half_resolution_particles{false};
    /// The smoke, steam and dust effects; poison clouds always show. It takes effect at the next
    /// start.
    bool smoke_and_dust{true};
    /// The particles' distortion passes, which bend the scene behind them. Without, their draws are
    /// left out.
    bool distortion{true};
    /// The material textures' anisotropic filtering: 0 off, else the most samples, 2 as the game.
    u32 anisotropic_filtering{2};
    /// How far from an island of the city the game shows its detailed models, in percent of its
    /// range (FarDetailLevels). GamePatches grows the game's own margins by it.
    u32 far_environment_detail{100};
    /// How far the environment's and the characters' models keep their finer meshes, in percent of
    /// the game's distances (DetailLevels), which GamePatches scales.
    u32 near_environment_detail{100};
    u32 character_detail{100};
    /// How far the game draws objects, in percent of its distances (DetailLevels): models up to 120
    /// times their box's radius, props within about 40 m of the player on each axis, and no farther
    /// than far_environment_detail keeps the areas. It takes effect at the next start.
    u32 object_distance{100};
    /// The gameplay cameras' field of view in percent of the game's own angle, a
    /// FieldOfViewLevels entry. Presets leave it.
    u32 field_of_view{100};
    /// How far the cameras shake, in percent of the game's own shake, a ScreenShakeLevels entry.
    /// The pad's rumble stays. Presets leave it.
    u32 screen_shake{100};
    /// The upscaler and its quality. Presets leave them.
    Upscaler upscaler{Upscaler::Off};
    UpscaleQuality upscale_quality{UpscaleQuality::Quality};
    /// How strongly the upscaled picture is sharpened, in percent, an UpscaleSharpeningLevels
    /// entry. 0 leaves the upscaler's picture as it is. Presets leave it.
    u32 upscale_sharpening{0};
    /// If frame_generation is true, frame_generation_version makes a frame after each of the
    /// game's (Motion Warp) or between each two (FSR 3.1), which the window shows while it is SDR.
    /// The renderer reads them when it starts. Presets leave them.
    bool frame_generation{false};
    FrameGenerationVersion frame_generation_version{
        Offered(FrameGenerationVersion::Fsr316)   ? FrameGenerationVersion::Fsr316
        : Offered(FrameGenerationVersion::Fsr314) ? FrameGenerationVersion::Fsr314
                                                  : FrameGenerationVersion::MotionWarp};
    /// How the game keeps its latency low; Reflex and Anti-Lag 2 fall back to Universal where the
    /// GPU lacks them. Presets leave it.
    LowLatency low_latency{LowLatency::Off};
    /// Whether the game draws its gravity meter with the special meter beside it, its health bar,
    /// and its crosshair and target markers. HudParts takes them. Presets leave them.
    bool hud_gravity_meter{true};
    bool hud_health_bar{true};
    bool hud_crosshair{true};
    /// The device memory GR2port keeps within, in MB, with fewer texture mip levels; 0 takes the
    /// driver's budget, or an integrated GPU's share of RAM (RamShare).
    u32 texture_streaming_mb{0};
    /// If max_gpu_clock is true, an Adreno that Turnip draws on keeps its top clock while the
    /// renderer's commands run. The renderer reads it when it starts. Presets leave it.
    bool max_gpu_clock{false};
    /// If pass_times is true, the renderer times each pass on the GPU, in the log and in the log
    /// folder's gr2port_pass_times.csv. It reads this when it starts. Presets leave it.
    bool pass_times{false};
};

/// Whether the game's frame may hold more items than at its own settings, for which GamePatches
/// gives the game room.
constexpr bool MoreItems(const Graphics& graphics) {
    return graphics.far_environment_detail >= FourfoldDetail ||
           graphics.near_environment_detail >= FourfoldDetail || graphics.shadow_distance > 100 ||
           graphics.object_distance > 100;
}

/// An integrated GPU's share of the installed RAM: what the game's process (about 4.2 GB) and the
/// system leave, and at least LeastRamShare.
inline constexpr u64 RamReserve = 6_GB;
inline constexpr u64 LeastRamShare = 2458_MB; // 2.4 GB
constexpr u64 RamShare(u64 installed) {
    return installed > RamReserve + LeastRamShare ? installed - RamReserve : LeastRamShare;
}

struct Preset {
    std::string_view key;
    std::string_view name;
    Quality shadows;
    Quality fog;
    Quality ambient_occlusion;
    Quality motion_blur;
    bool antialiasing;
    bool bloom;
    Outlines outlines;
    bool decals;
    bool glass_refraction;
    bool fog_shadows;
    bool half_resolution_particles;
    bool smoke_and_dust{true};
    bool distortion{true};
    u32 anisotropic_filtering;
    /// The level of detail distances, a FarDetailLevels and two DetailLevels entries.
    u32 far_environment_detail{100};
    u32 near_environment_detail{100};
    u32 character_detail{100};
    /// The aspect and render size the preset also sets, or empty to leave them, and with them its
    /// Dynamic Resolution.
    std::string_view aspect;
    std::string_view render_size;
    DynamicResolution dynamic_resolution{DynamicResolution::Off};
    /// Also sets VSync off and the gyro fixes of a device held upright, as GR2fork's Steam Deck
    /// preset does: Swap Gyro Yaw/Roll and Invert Gyro Yaw.
    bool handheld{false};
    /// The texture streaming budget in MB, 0 for Auto.
    u32 texture_streaming_mb{0};
    /// The shadow draw distance, a ShadowDistanceLevels entry, and the object draw distance, a
    /// DetailLevels entry.
    u32 shadow_distance{100};
    u32 object_distance{100};
};

/// From the cheapest to the finest; PS4 Original is the game's own.
inline constexpr std::array Presets{
    Preset{.key = "lowest",
           .name = "Lowest",
           .shadows = Quality::Off,
           .fog = Quality::Low,
           .ambient_occlusion = Quality::Off,
           .motion_blur = Quality::Off,
           .antialiasing = false,
           .bloom = false,
           .outlines = Outlines::Off,
           .decals = false,
           .glass_refraction = false,
           .fog_shadows = false,
           .half_resolution_particles = true,
           .anisotropic_filtering = 0},
    Preset{.key = "low",
           .name = "Low",
           .shadows = Quality::Low,
           .fog = Quality::Low,
           .ambient_occlusion = Quality::Off,
           .motion_blur = Quality::Off,
           .antialiasing = false,
           .bloom = true,
           .outlines = Outlines::Original,
           .decals = true,
           .glass_refraction = false,
           .fog_shadows = false,
           .half_resolution_particles = true,
           .anisotropic_filtering = 2},
#ifdef __ANDROID__
    // For a Snapdragon 8 Gen 2 handheld with a 1080p screen, such as the Retroid Pocket 6.
    Preset{.key = "mobile",
           .name = "Mobile",
           .shadows = Quality::Lowest,
           .fog = Quality::Low,
           .ambient_occlusion = Quality::Medium,
           .motion_blur = Quality::Off,
           .antialiasing = false,
           .bloom = true,
           .outlines = Outlines::Original,
           .decals = true,
           .glass_refraction = true,
           .fog_shadows = false,
           .half_resolution_particles = true,
           .anisotropic_filtering = 0,
           .near_environment_detail = 50,
           .character_detail = 25,
           .aspect = "16:9",
           .render_size = "1080p",
           .dynamic_resolution = DynamicResolution::Fps30,
           .handheld = true,
           .texture_streaming_mb = 4096,
           .shadow_distance = 50,
           .object_distance = 50},
#else
    Preset{.key = "steamdeck",
           .name = "Steam Deck",
           .shadows = Quality::Low,
           .fog = Quality::Low,
           .ambient_occlusion = Quality::Medium,
           .motion_blur = Quality::Off,
           .antialiasing = false,
           .bloom = true,
           .outlines = Outlines::Original,
           .decals = true,
           .glass_refraction = true,
           .fog_shadows = false,
           .half_resolution_particles = true,
           .anisotropic_filtering = 2,
           .aspect = "16:10",
           .render_size = "720p",
           .handheld = true,
           .texture_streaming_mb = 4096},
#endif
    Preset{.key = "medium",
           .name = "Medium",
           .shadows = Quality::Medium,
           .fog = Quality::Medium,
           .ambient_occlusion = Quality::Medium,
           .motion_blur = Quality::Low,
           .antialiasing = false,
           .bloom = true,
           .outlines = Outlines::Original,
           .decals = true,
           .glass_refraction = true,
           .fog_shadows = true,
           .half_resolution_particles = false,
           .anisotropic_filtering = 2},
    Preset{.key = "ps4",
           .name = "PS4 Original",
           .shadows = Quality::Original,
           .fog = Quality::Original,
           .ambient_occlusion = Quality::Original,
           .motion_blur = Quality::Original,
           .antialiasing = true,
           .bloom = true,
           .outlines = Outlines::Original,
           .decals = true,
           .glass_refraction = true,
           .fog_shadows = true,
           .half_resolution_particles = false,
           .anisotropic_filtering = 2},
    // Every pass, level of detail and shadow distance at its finest, and the whole texture budget.
    Preset{.key = "max",
           .name = "Max",
           .shadows = Quality::Max,
           .fog = Quality::Original,
           .ambient_occlusion = Quality::Original,
           .motion_blur = Quality::Original,
           .antialiasing = true,
           .bloom = true,
           .outlines = Outlines::Original,
           .decals = true,
           .glass_refraction = true,
           .fog_shadows = true,
           .half_resolution_particles = false,
           .anisotropic_filtering = 16,
           .far_environment_detail = FarDetailLevels.front(),
           .near_environment_detail = DetailLevels.front(),
           .character_detail = DetailLevels.front(),
           .texture_streaming_mb = 0,
           .shadow_distance = ShadowDistanceLevels.back(),
           .object_distance = DetailLevels.front()},
};

/// The preset's passes, with its key.
Graphics FromPreset(const Preset& preset);

/// The key of the preset that game and graphics match, or "custom".
std::string_view MatchPreset(const Game& game, const Graphics& graphics);

struct Values {
    Display display;
    Game game;
    Mouse mouse;
    Graphics graphics;
    OnScreen on_screen;
    Proxy proxy;
};

/// Any thread: the settings, read from config.json on first use.
Values Get();

/// Any thread: stores the settings and writes them to config.json, keeping its other sections.
bool Set(const Values& values);

/// Any thread: what a writer of config.json's other sections keeps of the file: the GR2port
/// section, holding the Halloween items' switch that older builds kept outside it.
nlohmann::json StoredSections();

/// Any thread: changes the stored settings with change, under the lock that Get and Set take, and
/// writes them to config.json.
bool Update(const std::function<void(Values&)>& change);

/// The settings in use, with the keys config.json holds them under, on one line. The proxy's
/// account is left out: the line goes to the log.
std::string Describe();

/// Any thread: whether this run draws with the experimental speedups. Settled when first asked.
bool Speedups();

/// The renderer, before anything asks Speedups(): this run draws without the speedups.
void TurnOffSpeedups();

} // namespace Gr2Port::Settings
