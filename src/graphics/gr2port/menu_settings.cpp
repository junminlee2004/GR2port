// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <cmath>
#include <initializer_list>
#include <string_view>

#include "core/game_check/game_patches.h"
#include "graphics/gr2port/low_latency.h"
#include "graphics/gr2port/menu_kit.h"
#include "graphics/gr2port/menu_settings.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/window.h"

namespace Gr2Port::MenuSettings {

namespace {

using MenuKit::Shown;
using Settings::Gigabytes;
using Settings::IndexOf;
using Settings::Quality;
using Settings::Values;

using Names = std::vector<std::string>;

constexpr u32 NvidiaVendor = 0x10de;

// A size's name as an internal resolution.
constexpr char InternalName[] = "{0} - internal";
// Monitor Resolution's first choice, with the size it gives.
constexpr char AutomaticName[] = "Automatic ({0})";
// A frame rate's name as Dynamic Resolution's target.
constexpr char TargetName[] = "{0} FPS Target";

std::atomic<u32> g_vendor{0};

Names Choices(std::initializer_list<const char*> names) {
    return Names(names.begin(), names.end());
}

// The names of choices, in their order.
Names NamesOf(const auto& choices) {
    Names names;
    for (const auto& choice : choices) {
        names.emplace_back(choice.name);
    }
    return names;
}

Names SwitchNames(const Values&) {
    return Choices({"On", "Off"});
}

Names DetailNames(const Values&) {
    return Choices({"400%", "200%", "150%", "PS4 Original", "75%", "50%", "25%"});
}

// Applies a preset as the launcher does. The settings no preset holds stay.
void ApplyPreset(Values& values, const Settings::Preset& preset) {
    Settings::Graphics graphics = Settings::FromPreset(preset);
    graphics.field_of_view = values.graphics.field_of_view;
    graphics.screen_shake = values.graphics.screen_shake;
    graphics.upscaler = values.graphics.upscaler;
    graphics.upscale_quality = values.graphics.upscale_quality;
    graphics.upscale_sharpening = values.graphics.upscale_sharpening;
    graphics.frame_generation = values.graphics.frame_generation;
    graphics.frame_generation_version = values.graphics.frame_generation_version;
    graphics.low_latency = values.graphics.low_latency;
    graphics.max_gpu_clock = values.graphics.max_gpu_clock;
    graphics.hud_gravity_meter = values.graphics.hud_gravity_meter;
    graphics.hud_health_bar = values.graphics.hud_health_bar;
    graphics.hud_crosshair = values.graphics.hud_crosshair;
    graphics.pass_times = values.graphics.pass_times;
    values.graphics = graphics;
    if (!preset.aspect.empty()) {
        values.game.aspect = std::string(preset.aspect);
        values.game.render_size = std::string(preset.render_size);
        values.game.render_internal = false;
        values.game.dynamic_resolution = preset.dynamic_resolution;
    }
    if (preset.handheld) {
        values.display.vsync = Settings::VSync::Off;
    }
}

struct UpscalerChoice {
    Settings::Upscaler upscaler;
    const char* name;
};

// The upscalers the row lists. DLSS needs an NVIDIA GPU, and XeSS Windows.
std::vector<UpscalerChoice> UpscalerChoices() {
    std::vector<UpscalerChoice> choices{{Settings::Upscaler::Off, "Off"}};
    if (Settings::Offered(Settings::Upscaler::Fsr3)) {
        choices.push_back({Settings::Upscaler::Fsr3, "FSR 3.1"});
    }
    if (Settings::Offered(Settings::Upscaler::Fsr4)) {
        choices.push_back({Settings::Upscaler::Fsr4, "FSR 4"});
    }
    if (Settings::Offered(Settings::Upscaler::Dlss) &&
        g_vendor.load(std::memory_order_relaxed) == NvidiaVendor) {
        choices.push_back({Settings::Upscaler::Dlss, "DLSS"});
    }
#ifdef _WIN32
    choices.push_back({Settings::Upscaler::Xess, "XeSS"});
#endif
    choices.push_back({Settings::Upscaler::Sgsr2, "SGSR 2"});
    choices.push_back({Settings::Upscaler::Fsr1, "FSR 1"});
    return choices;
}

struct LowLatencyChoice {
    Settings::LowLatency mode;
    const char* name;
};

// Off, the drivers' ways the GPU has, and Universal.
std::vector<LowLatencyChoice> LowLatencyChoices() {
    std::vector<LowLatencyChoice> choices{{Settings::LowLatency::Off, "Off"}};
    if (LowLatency::Has(Settings::LowLatency::Reflex)) {
        choices.push_back({Settings::LowLatency::Reflex, "NVIDIA Reflex"});
    }
    if (LowLatency::Has(Settings::LowLatency::AntiLag2)) {
        choices.push_back({Settings::LowLatency::AntiLag2, "AMD Anti-Lag 2"});
    }
    choices.push_back({Settings::LowLatency::Universal, "Universal"});
    return choices;
}

// The texture budgets: Auto, the launcher's sizes, and the saved one when it is none of them.
std::vector<u32> TextureBudgets(const Values& values) {
    std::vector<u32> budgets{0,    1024,  1536,  2048,  3072,  4096,  6144,
                             8192, 10240, 11264, 12288, 16384, 24576, 32768};
    if (std::ranges::find(budgets, values.graphics.texture_streaming_mb) == budgets.end()) {
        budgets.push_back(values.graphics.texture_streaming_mb);
    }
    return budgets;
}

// The monitor's sizes, and the saved one when it is none of them.
std::vector<Window::Size> Resolutions(const Values& values) {
    std::vector<Window::Size> sizes = Window::MonitorSizes();
    const auto saved = [&](const Window::Size& size) {
        return size.width == values.display.width && size.height == values.display.height;
    };
    if (std::ranges::none_of(sizes, saved)) {
        sizes.push_back({values.display.width, values.display.height});
    }
    return sizes;
}

// English text in the language the game shows, with value in the place of its {0}.
std::string Filled(std::string_view english, std::string_view value) {
    std::string text = Shown(english);
    text.replace(text.find("{0}"), 3, value);
    return text;
}

std::string SizeName(u32 width, u32 height) {
    return std::to_string(width) + " x " + std::to_string(height);
}

// Automatic, with the nits the display tells where it tells them, then the levels.
Names NitNames(const Settings::NitLevels& levels, float own) {
    Names names{"Automatic"};
    if (own > 0.0f) {
        names[0] = Filled(AutomaticName, std::to_string(std::lround(own)) + " nits");
    }
    for (int choice = 1; choice < levels.Count(); ++choice) {
        names.push_back(std::to_string(levels.Nits(choice)) + " nits");
    }
    return names;
}

Names PercentNames(const Settings::PercentLevels& levels) {
    Names names;
    for (int choice = 0; choice < levels.Count(); ++choice) {
        names.push_back(std::to_string(levels.Percent(choice)) + "%");
    }
    return names;
}

const auto Table = std::to_array<Setting>({
    {"Preset",
     [](const Values&) {
         Names names = NamesOf(Settings::Presets);
         names.emplace_back("Custom");
         return names;
     },
     [](const Values& values) {
         const std::string_view key = Settings::MatchPreset(values.game, values.graphics);
         return static_cast<int>(std::ranges::find(Settings::Presets, key, &Settings::Preset::key) -
                                 Settings::Presets.begin());
     },
     [](Values& values, int choice) { ApplyPreset(values, Settings::Presets[choice]); },
     "Sets the quality settings all at once, from Lowest to Max. PS4 Original draws the game as "
     "the PS4 does.",
     {Effect::Major, Effect::Major, Effect::Major},
     true},
    {"Field of View",
     [](const Values&) {
         Names names;
         for (const u32 level : Settings::FieldOfViewLevels) {
             names.push_back(level == 100 ? std::string{"PS4 Original"}
                                          : std::to_string(level) + "%");
         }
         return names;
     },
     [](const Values& values) {
         return IndexOf(Settings::FieldOfViewLevels, values.graphics.field_of_view, 4);
     },
     [](Values& values, int choice) {
         values.graphics.field_of_view = Settings::FieldOfViewLevels[choice];
     },
     "How wide the camera sees. A wider view shows more of the city at once, which draws more of "
     "it.",
     {Effect::Moderate, Effect::Moderate, Effect::Major}},
    {"Screen Shake",
     [](const Values&) {
         Names names;
         for (const u32 level : Settings::ScreenShakeLevels) {
             names.push_back(level == 0     ? std::string{"Off"}
                             : level == 100 ? std::string{"PS4 Original"}
                                            : std::to_string(level) + "%");
         }
         return names;
     },
     [](const Values& values) {
         return IndexOf(Settings::ScreenShakeLevels, values.graphics.screen_shake, 10);
     },
     [](Values& values, int choice) {
         values.graphics.screen_shake = Settings::ScreenShakeLevels[choice];
     },
     "How much the camera shakes at impacts and landings. Off keeps it still. The controller's "
     "rumble stays.",
     {Effect::NoEffect, Effect::NoEffect, Effect::NoEffect}},
    {"HUD Gravity Meter",
     &SwitchNames,
     [](const Values& values) { return values.graphics.hud_gravity_meter ? 0 : 1; },
     [](Values& values, int choice) { values.graphics.hud_gravity_meter = choice == 0; },
     "Shows the gravity meter and the special attack meter beside it.",
     {Effect::Minor, Effect::NoEffect, Effect::Minor}},
    {"HUD Health Bar",
     &SwitchNames,
     [](const Values& values) { return values.graphics.hud_health_bar ? 0 : 1; },
     [](Values& values, int choice) { values.graphics.hud_health_bar = choice == 0; },
     "Shows the health bar.",
     {Effect::Minor, Effect::NoEffect, Effect::Minor}},
    {"HUD Crosshair",
     &SwitchNames,
     [](const Values& values) { return values.graphics.hud_crosshair ? 0 : 1; },
     [](Values& values, int choice) { values.graphics.hud_crosshair = choice == 0; },
     "Shows the crosshair and the target markers.",
     {Effect::Minor, Effect::NoEffect, Effect::Minor}},
    {"Shadows",
     [](const Values&) {
         return Choices({"Max", "High", "PS4 Original", "Medium", "Low", "Lowest", "Off"});
     },
     [](const Values& values) {
         return IndexOf(Settings::ShadowQualities, values.graphics.shadows, 2);
     },
     [](Values& values, int choice) {
         values.graphics.shadows = Settings::ShadowQualities[choice];
     },
     "Sharpness of the sun's shadows. Higher settings use larger shadow maps. Medium, Low and "
     "Lowest also drop the shadows of small and distant objects.",
     {Effect::Major, Effect::Major, Effect::Major}},
    {"Shadow Draw Distance",
     [](const Values&) {
         Names names;
         for (const u32 level : Settings::ShadowDistanceLevels) {
             names.push_back(level == 100 ? std::string{"PS4 Original"}
                                          : std::to_string(level) + "%");
         }
         return names;
     },
     [](const Values& values) {
         return IndexOf(Settings::ShadowDistanceLevels, values.graphics.shadow_distance, 2);
     },
     [](Values& values, int choice) {
         values.graphics.shadow_distance = Settings::ShadowDistanceLevels[choice];
     },
     "How far from the camera the sun casts shadows. Higher values add shadows to distant "
     "buildings.",
     {Effect::Minor, Effect::Minor, Effect::Minor}},
    {"Volumetric Fog",
     [](const Values&) { return Choices({"PS4 Original", "Medium", "Low"}); },
     [](const Values& values) { return std::min(static_cast<int>(values.graphics.fog), 2); },
     [](Values& values, int choice) { values.graphics.fog = static_cast<Quality>(choice); },
     "Detail of the fog that fills the air and catches the light. Lower settings compute it in "
     "fewer, larger cells.",
     {Effect::Moderate, Effect::Minor, Effect::Minor}},
    {"Fog Shadows",
     &SwitchNames,
     [](const Values& values) { return values.graphics.fog_shadows ? 0 : 1; },
     [](Values& values, int choice) { values.graphics.fog_shadows = choice == 0; },
     "Lets the sun's shadows fall into the fog, forming shafts of light.",
     {Effect::Moderate, Effect::NoEffect, Effect::Minor}},
    {"Ambient Occlusion",
     [](const Values&) { return Choices({"PS4 Original", "Half Resolution", "Off"}); },
     [](const Values& values) {
         const Quality quality = values.graphics.ambient_occlusion;
         return quality == Quality::Original ? 0 : quality == Quality::Off ? 2 : 1;
     },
     [](Values& values, int choice) {
         values.graphics.ambient_occlusion = Settings::OcclusionQualities[choice];
     },
     "Soft shadows where surfaces meet, such as in corners and under objects. Half Resolution "
     "computes them at half size.",
     {Effect::Moderate, Effect::Minor, Effect::Minor}},
    {"Motion Blur",
     [](const Values&) { return Choices({"PS4 Original", "Low", "Off"}); },
     [](const Values& values) {
         const Quality quality = values.graphics.motion_blur;
         return quality == Quality::Original ? 0 : quality == Quality::Off ? 2 : 1;
     },
     [](Values& values, int choice) {
         values.graphics.motion_blur = Settings::MotionBlurQualities[choice];
     },
     "Blurs the picture as the camera and objects move. Low takes fewer samples. With an upscaler "
     "on, PS4 Original blurs as Low.",
     {Effect::Moderate, Effect::NoEffect, Effect::Minor}},
    {"Anti-Aliasing",
     &SwitchNames,
     [](const Values& values) { return values.graphics.antialiasing ? 0 : 1; },
     [](Values& values, int choice) { values.graphics.antialiasing = choice == 0; },
     "Smooths jagged edges with the game's own anti-aliasing. An upscaler replaces it while one is "
     "on, except FSR 1, which scales up the smoothed picture.",
     {Effect::Moderate, Effect::NoEffect, Effect::Minor},
     false,
     [](const Values& values) {
         return !Settings::ReplacesAntialiasing(values.graphics.upscaler);
     }},
    {"Bloom",
     &SwitchNames,
     [](const Values& values) { return values.graphics.bloom ? 0 : 1; },
     [](Values& values, int choice) { values.graphics.bloom = choice == 0; },
     "Glow around bright lights and the sky.",
     {Effect::Minor, Effect::NoEffect, Effect::Minor}},
    {"Outlines",
     [](const Values&) { return Choices({"Off", "PS4 Original", "Comic"}); },
     [](const Values& values) { return static_cast<int>(values.graphics.outlines); },
     [](Values& values, int choice) {
         values.graphics.outlines = static_cast<Settings::Outlines>(choice);
     },
     "The ink lines around characters and the city that give the game its comic look. Comic "
     "outlines every building against what lies behind it, as in the game's early builds, with "
     "stronger lines that keep their strength at any distance.",
     {Effect::Moderate, Effect::NoEffect, Effect::Minor}},
    {"Decals",
     &SwitchNames,
     [](const Values& values) { return values.graphics.decals ? 0 : 1; },
     [](Values& values, int choice) { values.graphics.decals = choice == 0; },
     "Dirt, markings and posters on the city's surfaces.",
     {Effect::Moderate, Effect::NoEffect, Effect::Minor}},
    {"Glass Refraction",
     &SwitchNames,
     [](const Values& values) { return values.graphics.glass_refraction ? 0 : 1; },
     [](Values& values, int choice) { values.graphics.glass_refraction = choice == 0; },
     "Lets glass bend the view behind it. Off draws glass over the view unbent. Water and effects "
     "bend it either way.",
     {Effect::Moderate, Effect::NoEffect, Effect::Minor}},
    {"Particles",
     [](const Values&) { return Choices({"Full Resolution", "Half Resolution"}); },
     [](const Values& values) { return values.graphics.half_resolution_particles ? 1 : 0; },
     [](Values& values, int choice) { values.graphics.half_resolution_particles = choice == 1; },
     "Resolution of sparks, flashes and other effects. Half Resolution draws them at half size: "
     "softer, and faster where effects fill the screen.",
     {Effect::Moderate, Effect::Minor, Effect::Minor}},
    {"Smoke and Dust",
     &SwitchNames,
     [](const Values& values) { return values.graphics.smoke_and_dust ? 0 : 1; },
     [](Values& values, int choice) { values.graphics.smoke_and_dust = choice == 0; },
     "Smoke, steam and dust from chimneys, fires and machines, and from your landings, runs and "
     "slides. Poison clouds always show.",
     {Effect::Minor, Effect::Minor, Effect::Minor}},
    {"Distortion",
     &SwitchNames,
     [](const Values& values) { return values.graphics.distortion ? 0 : 1; },
     [](Values& values, int choice) { values.graphics.distortion = choice == 0; },
     "Effects that bend the picture behind them, such as ripples and heat haze.",
     {Effect::Minor, Effect::NoEffect, Effect::Minor}},
    {"Anisotropic Filtering",
     [](const Values&) { return Choices({"Off", "2x (PS4)", "4x", "8x", "16x"}); },
     [](const Values& values) {
         return IndexOf(Settings::AnisotropyLevels, values.graphics.anisotropic_filtering, 1);
     },
     [](Values& values, int choice) {
         values.graphics.anisotropic_filtering = Settings::AnisotropyLevels[choice];
     },
     "Keeps textures sharp on surfaces seen at a slant, such as streets and floors. 2x matches the "
     "PS4.",
     {Effect::Moderate, Effect::NoEffect, Effect::NoEffect}},
    {"Texture Streaming",
     [](const Values& values) {
         Names names;
         for (const u32 budget : TextureBudgets(values)) {
             names.push_back(budget == 0 ? std::string{"Auto"} : Gigabytes(budget));
         }
         return names;
     },
     [](const Values& values) {
         const std::vector<u32> budgets = TextureBudgets(values);
         return static_cast<int>(std::ranges::find(budgets, values.graphics.texture_streaming_mb) -
                                 budgets.begin());
     },
     [](Values& values, int choice) {
         values.graphics.texture_streaming_mb = TextureBudgets(values)[choice];
     },
     "The most video memory the game may use in all. With less, textures keep fewer detail levels "
     "and can look blurry. Too little and the environment may not load. Auto takes what the "
     "graphics driver offers.",
     {Effect::Moderate, Effect::Major, Effect::Minor}},
    {"Character Detail",
     &DetailNames,
     [](const Values& values) {
         return IndexOf(Settings::DetailLevels, values.graphics.character_detail, 3);
     },
     [](Values& values, int choice) {
         values.graphics.character_detail = Settings::DetailLevels[choice];
     },
     "How far from the camera characters keep their detailed models.",
     {Effect::Major, Effect::Minor, Effect::Minor}},
    {"Near Environment LOD Quality",
     &DetailNames,
     [](const Values& values) {
         return IndexOf(Settings::DetailLevels, values.graphics.near_environment_detail, 3);
     },
     [](Values& values, int choice) {
         values.graphics.near_environment_detail = Settings::DetailLevels[choice];
     },
     "How far from the camera buildings and the ground keep their detailed models.",
     {Effect::Moderate, Effect::Moderate, Effect::Moderate}},
    {"Far Environment LOD Quality",
     [](const Values&) { return Choices({"400%", "200%", "150%", "PS4 Original"}); },
     [](const Values& values) {
         return IndexOf(Settings::FarDetailLevels, values.graphics.far_environment_detail, 3);
     },
     [](Values& values, int choice) {
         values.graphics.far_environment_detail = Settings::FarDetailLevels[choice];
     },
     "How far away distant objects show their detailed models in place of simpler ones.",
     {Effect::Moderate, Effect::Major, Effect::Major}},
    {"Object Draw Distance",
     &DetailNames,
     [](const Values& values) {
         return IndexOf(Settings::DetailLevels, values.graphics.object_distance, 3);
     },
     [](Values& values, int choice) {
         values.graphics.object_distance = Settings::DetailLevels[choice];
     },
     "How far away objects are drawn, and props such as benches and barrels.",
     {Effect::Minor, Effect::Moderate, Effect::Minor}},
    {"Upscaler",
     [](const Values&) { return NamesOf(UpscalerChoices()); },
     [](const Values& values) {
         const std::vector<UpscalerChoice> choices = UpscalerChoices();
         const auto found =
             std::ranges::find(choices, values.graphics.upscaler, &UpscalerChoice::upscaler);
         return found != choices.end() ? static_cast<int>(found - choices.begin()) : 0;
     },
     [](Values& values, int choice) {
         values.graphics.upscaler = UpscalerChoices()[choice].upscaler;
     },
     "Draws the scene at a lower resolution and rebuilds a sharp picture at the render resolution. "
     "It replaces the anti-aliasing.",
     {Effect::Major, Effect::Moderate, Effect::Minor}},
    {"Upscaler Quality",
     [](const Values& values) {
         // Each quality with the size the scene draws at, which no language changes.
         const GamePatches::Picture picture =
             GamePatches::PictureOf(values.game.aspect, values.game.render_size);
         const bool round_up = values.graphics.upscaler == Settings::Upscaler::Xess;
         Names names =
             Choices({"Native AA", "Quality", "Balanced", "Performance", "Ultra Performance"});
         for (size_t i = 0; i < names.size(); ++i) {
             const float ratio = Settings::UpscaleRatio(static_cast<Settings::UpscaleQuality>(i));
             names[i] = Shown(names[i]) + " (" +
                        SizeName(Settings::SceneSize(picture.width, ratio, round_up),
                                 Settings::SceneSize(picture.height, ratio, round_up)) +
                        ")";
         }
         return names;
     },
     [](const Values& values) { return static_cast<int>(values.graphics.upscale_quality); },
     [](Values& values, int choice) {
         values.graphics.upscale_quality = static_cast<Settings::UpscaleQuality>(choice);
     },
     "How much smaller than the render resolution the upscaler draws the scene. Native AA draws it "
     "at full size; Ultra Performance at a third, the fastest and softest.",
     {Effect::Major, Effect::Major, Effect::Minor},
     false,
     // An internal resolution or Dynamic Resolution sets the scene's size itself.
     [](const Values& values) { return Settings::UpscaleQualityAvailable(values.game); }},
    {"Upscaler Sharpening",
     [](const Values&) {
         Names names;
         for (const u32 level : Settings::UpscaleSharpeningLevels) {
             names.push_back(level == 0 ? std::string{"Off"} : std::to_string(level) + "%");
         }
         return names;
     },
     [](const Values& values) {
         return IndexOf(Settings::UpscaleSharpeningLevels, values.graphics.upscale_sharpening, 0);
     },
     [](Values& values, int choice) {
         values.graphics.upscale_sharpening = Settings::UpscaleSharpeningLevels[choice];
     },
     "Sharpens the upscaler's picture. Off leaves it as the upscaler made it.",
     {Effect::Minor, Effect::Minor, Effect::Minor}},
    // Off, then the versions this build offers, in the order of Settings::FrameGenerationVersion:
    // only the last ones can be left out. Off keeps the version.
    {"Frame Generation",
     [](const Values&) {
         return Settings::Offered(Settings::FrameGenerationVersion::Fsr316)
                    ? Choices({"Off", "Motion Warp", "FSR 3.1.4", "FSR 3.1.6"})
                : Settings::Offered(Settings::FrameGenerationVersion::Fsr314)
                    ? Choices({"Off", "Motion Warp", "FSR 3.1.4"})
                    : Choices({"Off", "Motion Warp"});
     },
     [](const Values& values) {
         return values.graphics.frame_generation
                    ? 1 + static_cast<int>(values.graphics.frame_generation_version)
                    : 0;
     },
     [](Values& values, int choice) {
         values.graphics.frame_generation = choice != 0;
         if (choice != 0) {
             values.graphics.frame_generation_version =
                 static_cast<Settings::FrameGenerationVersion>(choice - 1);
         }
     },
     "Makes a frame between each two the game draws, for smoother motion, at the cost of a little "
     "more input delay.",
     {Effect::Major, Effect::Moderate, Effect::Major}},
    {"Low Latency",
     [](const Values&) { return NamesOf(LowLatencyChoices()); },
     [](const Values& values) {
         // A mode the GPU lacks runs as Universal, the last choice.
         const std::vector<LowLatencyChoice> choices = LowLatencyChoices();
         const auto found =
             std::ranges::find(choices, values.graphics.low_latency, &LowLatencyChoice::mode);
         return static_cast<int>((found != choices.end() ? found : choices.end() - 1) -
                                 choices.begin());
     },
     [](Values& values, int choice) {
         values.graphics.low_latency = LowLatencyChoices()[choice].mode;
     },
     "Starts each frame as late as it can, so the picture shows your input sooner. Universal works "
     "on any graphics card.",
     {Effect::Minor, Effect::NoEffect, Effect::Major}},
    {"Aspect Ratio",
     [](const Values&) { return NamesOf(GamePatches::Aspects); },
     [](const Values& values) { return GamePatches::AspectChoice(values.game.aspect); },
     [](Values& values, int choice) {
         values.game.aspect = std::string(GamePatches::Aspects[choice].name);
     },
     "Shape of the picture. Pick your monitor's shape to fill the screen.",
     {Effect::Major, Effect::Major, Effect::Minor},
     false,
     // An internal resolution takes the monitor's shape.
     [](const Values& values) { return !values.game.render_internal; }},
    {"Resolution",
     [](const Values&) {
         // The sizes, then each as an internal resolution.
         Names names = NamesOf(GamePatches::RenderSizes);
         for (const GamePatches::RenderSize& size : GamePatches::RenderSizes) {
             names.push_back(Filled(InternalName, size.name));
         }
         return names;
     },
     [](const Values& values) {
         const int size = GamePatches::RenderSizeChoice(values.game.render_size);
         return values.game.render_internal
                    ? size + static_cast<int>(GamePatches::RenderSizes.size())
                    : size;
     },
     [](Values& values, int choice) {
         const size_t count = GamePatches::RenderSizes.size();
         const size_t size = static_cast<size_t>(choice) % count;
         values.game.render_size = std::string(GamePatches::RenderSizes[size].name);
         values.game.render_internal = static_cast<size_t>(choice) >= count;
     },
     "Resolution the game draws at. Higher is sharper and slower; 1080p matches the PS4. The "
     "internal choices show the game at the screen's resolution and draw the 3D scene at the "
     "chosen one, scaled up or down to the screen.",
     {Effect::Major, Effect::Major, Effect::Minor}},
    {"Dynamic Resolution",
     [](const Values&) {
         // Off, then the target frame rates, whose numbers no language changes.
         Names names{"Off"};
         for (const u32 fps : {30u, 60u, 120u, 144u}) {
             names.push_back(Filled(TargetName, std::to_string(fps)));
         }
         return names;
     },
     [](const Values& values) { return static_cast<int>(values.game.dynamic_resolution); },
     [](Values& values, int choice) {
         values.game.dynamic_resolution = static_cast<Settings::DynamicResolution>(choice);
     },
     "Draws the 3D scene at a lower resolution while the graphics card falls behind the target "
     "frame rate, down to a third of the Resolution, and at the full Resolution while it keeps "
     "up. With an upscaler on, the upscaler rebuilds the picture at the Resolution.",
     {Effect::Major, Effect::NoEffect, Effect::NoEffect},
     false,
     // An internal resolution sets the scene's size itself.
     [](const Values& values) { return Settings::DynamicResolutionAvailable(values.game); }},
    {"Display Mode",
     [](const Values&) { return Choices({"Windowed", "Fullscreen", "Exclusive Fullscreen"}); },
     [](const Values& values) {
         return values.display.fullscreen ? (values.display.exclusive ? 2 : 1) : 0;
     },
     [](Values& values, int choice) {
         values.display.fullscreen = choice != 0;
         values.display.exclusive = choice == 2;
     },
     "Shows the game in a window, in a borderless window that fills the screen, or in exclusive "
     "fullscreen.",
     {Effect::Minor, Effect::Moderate, Effect::Minor}},
    {"Monitor Resolution",
     [](const Values& values) {
         // Automatic, with the monitor's desktop mode, then the monitor's sizes.
         const Window::Size desktop = Window::MonitorDesktopSize();
         Names names{Filled(AutomaticName, SizeName(desktop.width, desktop.height))};
         for (const Window::Size& size : Resolutions(values)) {
             names.push_back(SizeName(size.width, size.height));
         }
         return names;
     },
     [](const Values& values) {
         if (values.display.automatic_size) {
             return 0;
         }
         const std::vector<Window::Size> sizes = Resolutions(values);
         const auto found = std::ranges::find_if(sizes, [&](const Window::Size& size) {
             return size.width == values.display.width && size.height == values.display.height;
         });
         return 1 + static_cast<int>(found - sizes.begin());
     },
     [](Values& values, int choice) {
         values.display.automatic_size = choice == 0;
         if (choice > 0) {
             const Window::Size size = Resolutions(values)[choice - 1];
             values.display.width = size.width;
             values.display.height = size.height;
         }
     },
     "Size of the window, or the screen's resolution in exclusive fullscreen. Your monitor's own "
     "resolution gives the sharpest picture. Automatic takes the screen's resolution at each "
     "start.",
     {Effect::Minor, Effect::Moderate, Effect::Minor}},
    {"VSync", [](const Values&) { return Choices({"Off", "Double Buffered", "Triple Buffered"}); },
     [](const Values& values) { return static_cast<int>(values.display.vsync); },
     [](Values& values, int choice) {
         values.display.vsync = static_cast<Settings::VSync>(choice);
     },
     "Waits for the monitor's refresh to show each frame, which stops tearing. Triple Buffered "
     "queues one more frame: steadier, with a little more delay."},
    {"FPS Cap",
     [](const Values&) {
         Names names;
         for (const GamePatches::FrameRate& rate : GamePatches::FrameRates) {
             names.push_back(std::to_string(rate.fps) + " FPS");
         }
         return names;
     },
     [](const Values& values) { return GamePatches::FrameRateChoice(values.game.frame_rate); },
     [](Values& values, int choice) {
         values.game.frame_rate = GamePatches::FrameRates[choice].fps;
     },
     "Highest frame rate the game runs at. 30 FPS matches the PS4. Higher caps are smoother and "
     "work the graphics card and processor harder. Lower caps ease them, and the game keeps its "
     "full speed."},
#ifndef __ANDROID__
    {"HDR", &SwitchNames, [](const Values& values) { return values.display.hdr ? 0 : 1; },
     [](Values& values, int choice) { values.display.hdr = choice == 0; },
     "Brighter highlights on an HDR display. On Windows the game turns the display's HDR on, and "
     "off again when it closes; elsewhere turn it on in the system's display settings. Without it "
     "the game shows SDR."},
    {"HDR Peak Brightness",
     [](const Values&) {
         return NitNames(Settings::HdrPeakLevels, Window::DisplayHdr().peak_nits);
     },
     [](const Values& values) {
         return Settings::HdrPeakLevels.Choice(values.display.hdr_peak_nits);
     },
     [](Values& values, int choice) {
         values.display.hdr_peak_nits = Settings::HdrPeakLevels.Nits(choice);
     },
     "How bright the game's brightest highlights get. Set it to your display's peak; Automatic "
     "takes the peak the system reports.",
     {},
     false,
     [](const Values& values) { return values.display.hdr; }},
    {"HDR Paper White",
     [](const Values&) {
         return NitNames(Settings::HdrPaperWhiteLevels, Window::DisplayHdr().white_nits);
     },
     [](const Values& values) {
         return Settings::HdrPaperWhiteLevels.Choice(values.display.hdr_paper_white_nits);
     },
     [](Values& values, int choice) {
         values.display.hdr_paper_white_nits = Settings::HdrPaperWhiteLevels.Nits(choice);
     },
     "How bright white is in the game's picture and menus. Automatic matches the desktop's white "
     "where the system reports it.",
     {},
     false,
     [](const Values& values) { return values.display.hdr; }},
#endif
    {"Contrast", [](const Values&) { return PercentNames(Settings::ContrastLevels); },
     [](const Values& values) { return Settings::ContrastLevels.Choice(values.display.contrast); },
     [](Values& values, int choice) {
         values.display.contrast = Settings::ContrastLevels.Percent(choice);
     },
     "How far apart the dark and bright parts of the picture are. 100% is the game's own "
     "picture."},
    {"Saturation", [](const Values&) { return PercentNames(Settings::SaturationLevels); },
     [](const Values& values) {
         return Settings::SaturationLevels.Choice(values.display.saturation);
     },
     [](Values& values, int choice) {
         values.display.saturation = Settings::SaturationLevels.Percent(choice);
     },
     "How strong the picture's colors are. 0% is black and white, and 100% is the game's own "
     "picture."},
#ifdef __ANDROID__
    // Stays last: ListedCount leaves it out where Turnip does not draw.
    {"Max GPU Clock", &SwitchNames,
     [](const Values& values) { return values.graphics.max_gpu_clock ? 0 : 1; },
     [](Values& values, int choice) { values.graphics.max_gpu_clock = choice == 0; },
     "Pins the GPU clock to the maximum for Adreno GPUs."},
#endif
});

#ifdef __ANDROID__
std::atomic<bool> g_turnip{false};
#endif

} // namespace

std::span<const Setting> All() {
    return Table;
}

int ListedCount() {
    const int count = static_cast<int>(Table.size());
#ifdef __ANDROID__
    return g_turnip.load(std::memory_order_relaxed) ? count : count - 1;
#else
    return count;
#endif
}

bool Available(const Setting& setting, const Values& values) {
    return setting.available == nullptr || setting.available(values);
}

int CycleCount(const Setting& setting, const Values& values) {
    const int count = static_cast<int>(setting.names(values).size());
    return setting.custom_last ? count - 1 : count;
}

void SetGpuVendor(u32 vendor) {
    g_vendor.store(vendor, std::memory_order_relaxed);
}

#ifdef __ANDROID__
void SetTurnip(bool draws) {
    g_turnip.store(draws, std::memory_order_relaxed);
}
#endif

} // namespace Gr2Port::MenuSettings
