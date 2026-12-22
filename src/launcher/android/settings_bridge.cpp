// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The Android launcher's settings screen (android/src/.../LauncherActivity.java) reads and changes
// the settings through these calls, before the game starts in the same process. They give it pages
// of rows as UTF-8 JSON: the pause menu's Graphics Settings rows split into a Display and a
// Graphics page, then the pages of the desktop launcher's Setup dialog that apply on Android.

#include <algorithm>
#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <jni.h>
#include <nlohmann/json.hpp>

#include "common/logging/log.h"
#include "common/path_util.h"
#include "common/scm_rev.h"
#include "core/core_settings.h"
#include "core/game_check/game_check.h"
#include "core/game_check/game_patches.h"
#include "core/language/language.h"
#include "core/recompiled/recompiled.h"
#include "core/user_settings.h"
#include "input/game_functions.h"
#include "input/input_handler.h"
#include "input/pad_bindings.h"
#include "launcher/input_config.h"

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/graphics_menu.h"
#include "graphics/gr2port/settings.h"

namespace Gr2Port::Launcher {

namespace {

namespace Game = Input::GameFunctions;

using json = nlohmann::json;

// The pause menu's rows the Display page shows, in its order. The Graphics page shows the others
// but those of a desktop's window.
constexpr std::array<std::string_view, 10> DisplayRows{
    "Resolution", "Dynamic Resolution", "Aspect Ratio",        "FPS Cap",          "VSync",
    "Upscaler",   "Upscaler Quality",   "Upscaler Sharpening", "Frame Generation", "Low Latency"};
constexpr std::array<std::string_view, 2> WindowRows{"Display Mode", "Monitor Resolution"};
// The pause menu's rows the Display page shows as sliders below those.
struct PercentRow {
    std::string_view label;
    u32 Settings::Display::* setting;
    Settings::PercentLevels levels;
};
constexpr std::array PercentRows{
    PercentRow{"Contrast", &Settings::Display::contrast, Settings::ContrastLevels},
    PercentRow{"Saturation", &Settings::Display::saturation, Settings::SaturationLevels},
};
constexpr std::string_view PresetRow = "Preset";
// The Graphics page's row for an Adreno, which shows what it does below it.
constexpr std::string_view ClockRow = "Max GPU Clock";

struct Toggle {
    std::string_view text;
    bool (CoreSettingsImpl::*get)() const;
    void (CoreSettingsImpl::*set)(bool, bool);
    bool fallback;
};

// The desktop Setup dialog's controller switches, the settings they show and their defaults.
constexpr std::array Toggles{
    Toggle{"Enable Motion Controls", &CoreSettingsImpl::IsMotionControlsEnabled,
           &CoreSettingsImpl::SetMotionControlsEnabled, true},
    Toggle{"Swap Gyro Yaw/Roll (Handheld)", &CoreSettingsImpl::IsGyroSwapYawRoll,
           &CoreSettingsImpl::SetGyroSwapYawRoll, false},
    Toggle{"Invert Gyro Yaw", &CoreSettingsImpl::IsGyroInvertYaw,
           &CoreSettingsImpl::SetGyroInvertYaw, false},
    Toggle{"Invert Gyro Pitch", &CoreSettingsImpl::IsGyroInvertX, &CoreSettingsImpl::SetGyroInvertX,
           false},
    Toggle{"Invert Gyro Roll", &CoreSettingsImpl::IsGyroInvertRoll,
           &CoreSettingsImpl::SetGyroInvertRoll, false},
    Toggle{"Enable Vibration", &CoreSettingsImpl::IsVibrationEnabled,
           &CoreSettingsImpl::SetVibrationEnabled, true},
};
// The switches a handheld preset turns on.
constexpr size_t GyroSwapToggle = 1;
constexpr size_t GyroYawToggle = 2;
constexpr int MaxGyroDeadzone = 20;

// The deadzone lines of the input config, in the order of AxisNames: each stick's and then each
// trigger's minimum and maximum, with the defaults of the input config the game writes.
struct Axis {
    std::string_view heading;
    std::array<int, 2> fallback;
    bool trigger;
};
constexpr std::array<Axis, AxisNames.size()> Axes{
    Axis{"Left Stick", {25, DeadzoneHigh}, false},
    Axis{"Right Stick", {15, DeadzoneHigh}, false},
    Axis{"Left Trigger", {1, DeadzoneHigh}, true},
    Axis{"Right Trigger", {1, DeadzoneHigh}, true},
};

// The button prompts setting's values and their names.
constexpr std::array<std::pair<std::string_view, std::string_view>, 8> PromptChoices{{
    {"Automatic", "auto"},
    {"Touchscreen", "touchscreen"},
    {"PlayStation", "playstation"},
    {"Xbox", "xbox"},
    {"Nintendo Switch", "switch"},
    {"Steam Deck", "steamdeck"},
    {"Steam Controller", "steamcontroller"},
    {"Keyboard and Mouse", "keyboard"},
}};

// The sensitivity sliders of the System Menu's Camera Configuration page, in its order: the game's
// own two, then those of the Special Attack's flight and Panther Mode. Each shows the page's place,
// 0 to 100 with 50 for the game's default; its setting holds twice that, in percent of the default.
struct Sensitivity {
    std::string_view text;
    u32 Settings::Mouse::* setting;
};
constexpr std::array Sensitivities{
    Sensitivity{"Motion Sensitivity", &Settings::Mouse::motion_sensitivity},
    Sensitivity{"Camera Sensitivity", &Settings::Mouse::camera_sensitivity},
    Sensitivity{"Special Attack Camera Sensitivity", &Settings::Mouse::special_attack_camera},
    Sensitivity{"Panther Mode Camera Sensitivity", &Settings::Mouse::panther_camera},
};
constexpr int SensitivityPlaces = 100;
constexpr int SensitivityStep = 2;

// What the screen shows and changes. The emulator's settings change in place; Save writes them.
struct Model {
    bool open = false;
    Settings::Values values;
    std::filesystem::path input_config;
    Deadzones deadzones{};
    Deadzones saved_deadzones{};
    // The pad buttons of the game's functions, which the Button Bindings page changes.
    PadBindings pad;
    PadBindings saved_pad;
    User* player = nullptr;
    std::string online_id;
    std::string password;
    // Why the last folder picked for the game is not the game's folder, or empty.
    std::string folder_refusal;
    // The Cheats & Extras patches whose switches show the ones under them.
    std::set<std::string> open_extras;
};

Model g_model;

// A row: what the screen shows, and how a value the screen sends changes the model. Headings and
// notes take no values.
struct Row {
    json shown;
    std::function<void(const std::string&)> change;
};

struct Page {
    std::string_view title;
    std::vector<Row> rows;
};

json Heading(std::string_view text) {
    return {{"kind", "heading"}, {"label", text}};
}

json Note(std::string_view text) {
    return {{"kind", "note"}, {"label", text}};
}

// A choice row. If available is false, it shows disabled and keeps its choice.
json Choice(std::string_view label, const std::vector<std::string>& names, int choice, int picks,
            bool available = true) {
    return {{"kind", "choice"}, {"label", label}, {"choices", names},
            {"choice", choice}, {"picks", picks}, {"available", available}};
}

// A switch row. If available is false, it shows disabled and keeps its state.
json Switch(std::string_view label, bool on, bool available = true) {
    return {{"kind", "switch"}, {"label", label}, {"on", on}, {"available", available}};
}

json Slider(std::string_view label, int low, int high, int value, int fallback,
            std::string_view unit) {
    return {{"kind", "slider"}, {"label", label},       {"low", low},  {"high", high},
            {"value", value},   {"fallback", fallback}, {"unit", unit}};
}

// A button. The screen does what its action names and sends the result as the row's value; an empty
// action sends nothing.
json Button(std::string_view label, std::string_view action) {
    return {{"kind", "button"}, {"label", label}, {"action", action}};
}

// A function of the game and the pad buttons that do it, by the input config's names; the screen
// names them as layout's prompts show them. The screen takes a pad button for it and sends that
// name, or nothing to leave the function without a button. If together is true, it takes two
// buttons held together, the first held while the second is pressed ("l3,r2").
json Binding(std::string_view label, const std::vector<std::string>& inputs, bool together,
             std::string_view layout) {
    return {{"kind", "binding"},
            {"label", label},
            {"inputs", inputs},
            {"together", together},
            {"layout", layout}};
}

json Text(std::string_view label, std::string_view text, bool secret) {
    return {{"kind", "text"}, {"label", label}, {"text", text}, {"secret", secret}};
}

int Number(const std::string& value) {
    return std::stoi(value);
}

bool On(const std::string& value) {
    return value == "1";
}

// A row of the pause menu's page. Its On and Off choices show as a switch.
Row MenuRow(size_t setting) {
    Model& m = g_model;
    const std::string_view label = GraphicsMenu::SettingLabel(setting);
    const std::vector<std::string> names = GraphicsMenu::SettingNames(setting, m.values);
    const int choice = GraphicsMenu::SettingChoice(setting, m.values);
    if (names == std::vector<std::string>{"On", "Off"}) {
        return {Switch(label, choice == 0, GraphicsMenu::SettingAvailable(setting, m.values)),
                [setting](const std::string& value) {
                    if (GraphicsMenu::SettingAvailable(setting, g_model.values)) {
                        GraphicsMenu::ChooseSetting(setting, g_model.values, On(value) ? 0 : 1);
                    }
                }};
    }
    const int picks = GraphicsMenu::SettingPicks(setting, m.values);
    return {Choice(label, names, choice, picks, GraphicsMenu::SettingAvailable(setting, m.values)),
            [setting, label](const std::string& value) {
                const int picked = Number(value);
                if (picked < 0 || picked >= GraphicsMenu::SettingPicks(setting, g_model.values) ||
                    !GraphicsMenu::SettingAvailable(setting, g_model.values)) {
                    return;
                }
                GraphicsMenu::ChooseSetting(setting, g_model.values, picked);
                // As on the desktop, a handheld preset also turns the handheld's gyro switches on.
                if (label == PresetRow && Settings::Presets[picked].handheld) {
                    (CoreSettings.*Toggles[GyroSwapToggle].set)(true, false);
                    (CoreSettings.*Toggles[GyroYawToggle].set)(true, false);
                }
            }};
}

std::optional<size_t> FindMenuRow(std::string_view label) {
    for (size_t i = 0; i < GraphicsMenu::SettingCount(); i++) {
        if (GraphicsMenu::SettingLabel(i) == label) {
            return i;
        }
    }
    return std::nullopt;
}

Page DisplayPage() {
    Page page{"Display", {}};
    for (const std::string_view label : DisplayRows) {
        if (const std::optional<size_t> setting = FindMenuRow(label)) {
            page.rows.push_back(MenuRow(*setting));
        }
    }
    for (const PercentRow& row : PercentRows) {
        const int low = static_cast<int>(row.levels.low);
        const int high = static_cast<int>(row.levels.high);
        json slider =
            Slider(row.label, low, high, static_cast<int>(g_model.values.display.*row.setting),
                   static_cast<int>(Settings::Display{}.*row.setting), "%");
        slider["step"] = row.levels.step;
        page.rows.push_back(
            {std::move(slider), [setting = row.setting, low, high](const std::string& value) {
                 g_model.values.display.*setting =
                     static_cast<u32>(std::clamp(Number(value), low, high));
             }});
    }
    page.rows.push_back(
        {Switch("Experimental Speedups", g_model.values.display.experimental_speedups),
         [](const std::string& value) {
             g_model.values.display.experimental_speedups = On(value);
         }});
    page.rows.push_back({Note("Rendering changes made for Android's GPUs, on by default on Android "
                              "and off elsewhere. A change takes effect at the next start."),
                         nullptr});
    return page;
}

// The renderer's Vulkan driver: GR2port's own for the GPU, the system's, or one the player
// installed. The renderer's loader opens once, so the screen starts the app again after each of
// these rows changes (restart).
void DriverRows(Page& page) {
    const std::vector<InstalledDriver> installed = InstalledDrivers();
    const std::string chosen = ChosenDriver();
    std::vector<std::string> names{"Bundled " + std::string{BundledDriver()}, "System"};
    int choice = chosen == SystemDriver ? 1 : 0;
    for (const InstalledDriver& driver : installed) {
        if (driver.folder == chosen) {
            choice = static_cast<int>(names.size());
        }
        names.push_back(driver.name);
    }
    page.rows.push_back({Heading("GPU Driver"), nullptr});
    json driver = Choice("Driver", names, choice, static_cast<int>(names.size()));
    driver["restart"] = true;
    page.rows.push_back({std::move(driver), [installed](const std::string& value) {
                             const int picked = Number(value);
                             if (picked == 0) {
                                 ChooseDriver({});
                             } else if (picked == 1) {
                                 ChooseDriver(SystemDriver);
                             } else if (picked >= 2 &&
                                        static_cast<size_t>(picked - 2) < installed.size()) {
                                 ChooseDriver(installed[picked - 2].folder);
                             }
                         }});
    // The screen installs the package the player picks and sends its folder.
    json install = Button("Install Driver...", "install_driver");
    install["restart"] = true;
    page.rows.push_back({std::move(install), [](const std::string& value) {
                             if (!value.empty()) {
                                 ChooseDriver(value);
                             }
                         }});
    if (choice >= 2) {
        json remove = Button("Delete Driver", "");
        remove["restart"] = true;
        page.rows.push_back(
            {std::move(remove), [chosen](const std::string&) { DeleteDriver(chosen); }});
    }
}

Page GraphicsPage() {
    Page page{"Graphics", {}};
    DriverRows(page);
    page.rows.push_back({Heading("Graphics"), nullptr});
    for (size_t i = 0; i < GraphicsMenu::SettingCount(); i++) {
        const std::string_view label = GraphicsMenu::SettingLabel(i);
        if (std::ranges::find(DisplayRows, label) == DisplayRows.end() &&
            std::ranges::find(WindowRows, label) == WindowRows.end() &&
            std::ranges::find(PercentRows, label, &PercentRow::label) == PercentRows.end()) {
            page.rows.push_back(MenuRow(i));
            if (label == ClockRow) {
                page.rows.push_back({Note(GraphicsMenu::SettingTip(i)), nullptr});
            }
        }
    }
    page.rows.push_back(
        {Note("Mobile also sets Aspect Ratio, Resolution, Dynamic Resolution and VSync on the "
              "Display page, and Swap Gyro Yaw/Roll and Invert Gyro Yaw on the Controller page. "
              "Changing a choice makes the preset Custom."),
         nullptr});
    return page;
}

Page ControllerPage() {
    Model& m = g_model;
    Page page{"Controller", {}};
    page.rows.push_back({Heading("Controller"), nullptr});
    for (size_t i = 0; i < Toggles.size(); i++) {
        page.rows.push_back(
            {Switch(Toggles[i].text, (CoreSettings.*Toggles[i].get)()),
             [i](const std::string& value) { (CoreSettings.*Toggles[i].set)(On(value), false); }});
    }
    page.rows.push_back({Slider("Gyro Deadzone", 0, MaxGyroDeadzone, CoreSettings.GetGyroDeadzone(),
                                InputSettings{}.gyro_deadzone.value, "\u00b0/s"),
                         [](const std::string& value) {
                             CoreSettings.SetGyroDeadzone(
                                 std::clamp(Number(value), 0, MaxGyroDeadzone), false);
                         }});
    if (m.input_config.empty()) {
        page.rows.push_back({Note("The deadzones show once the game is in its folder."), nullptr});
    } else {
        for (size_t axis = 0; axis < Axes.size(); axis++) {
            page.rows.push_back({Heading(Axes[axis].heading), nullptr});
            // A trigger keeps its maximum above its minimum: moving one past the other moves the
            // other with it.
            const bool trigger = Axes[axis].trigger;
            for (size_t bound = 0; bound < 2; bound++) {
                const int low = trigger && bound == 1 ? DeadzoneLow + 1 : DeadzoneLow;
                const int high = trigger && bound == 0 ? TriggerDeadzoneHigh : DeadzoneHigh;
                page.rows.push_back(
                    {Slider(bound == 0 ? "Min Deadzone" : "Max Deadzone", low, high,
                            m.deadzones[axis][bound], Axes[axis].fallback[bound], ""),
                     [axis, bound, low, high, trigger](const std::string& value) {
                         std::array<int, 2>& zone = g_model.deadzones[axis];
                         zone[bound] = std::clamp(Number(value), low, high);
                         if (trigger && bound == 0) {
                             zone[1] = std::max(zone[1], zone[0] + 1);
                         } else if (trigger) {
                             zone[0] = std::min(zone[0], zone[1] - 1);
                         }
                     }});
            }
        }
    }
    page.rows.push_back({Heading("Controller Sensitivity"), nullptr});
    for (const Sensitivity& sensitivity : Sensitivities) {
        page.rows.push_back(
            {Slider(
                 sensitivity.text, 0, SensitivityPlaces,
                 std::min(static_cast<int>(m.values.mouse.*sensitivity.setting) / SensitivityStep,
                          SensitivityPlaces),
                 static_cast<int>(Settings::Mouse{}.*sensitivity.setting) / SensitivityStep, ""),
             [setting = sensitivity.setting](const std::string& value) {
                 g_model.values.mouse.*setting = static_cast<u32>(
                     std::clamp(Number(value), 0, SensitivityPlaces) * SensitivityStep);
             }});
    }
    page.rows.push_back({Heading("Buttons"), nullptr});
    std::vector<std::string> prompts;
    int prompt = 0;
    for (size_t i = 0; i < PromptChoices.size(); i++) {
        prompts.emplace_back(PromptChoices[i].first);
        if (PromptChoices[i].second == m.values.mouse.prompts) {
            prompt = static_cast<int>(i);
        }
    }
    page.rows.push_back(
        {Choice("Button Prompts", prompts, prompt, static_cast<int>(prompts.size())),
         [](const std::string& value) {
             const int picked = Number(value);
             if (picked >= 0 && picked < static_cast<int>(PromptChoices.size())) {
                 g_model.values.mouse.prompts = std::string(PromptChoices[picked].second);
             }
         }});
    return page;
}

// The PlayStation button a function is on in a control type, or empty when the type uses a
// stick, a touch pad flick or a button held with another, as in the desktop launcher's dialog.
std::string_view GameButton(const Game::Function& function, u32 type) {
    const auto buttons = Input::PadBindings::GameButtons();
    if (std::ranges::find(buttons, function.output) != buttons.end()) {
        return function.output;
    }
    if (function.name == "gr2_evade" && type == 0) {
        return "r2";
    }
    if (function.name == "gr2_normal_style") {
        return type == 0 ? "touchpad_center" : type >= 2 ? "r2" : "";
    }
    return {};
}

// The input config name of a photo function's pad binding, after its key line's
// ("gr2_hide_ui" -> "gr2_hide_ui_pad"); empty for a function without one.
std::string PhotoName(const Game::Function& function) {
    std::string name = std::string(function.name) + "_pad";
    const auto photo = Input::PadBindings::PhotoFunctions();
    return std::ranges::find(photo, name) != photo.end() ? name : std::string{};
}

// The desktop launcher's Button Bindings dialog as a page: the game's functions that are on one
// PlayStation button in the control type the game used last, and the photo mode's, each with the
// pad buttons that do it. A pad button given to a function leaves the function it did.
Page BindingsPage() {
    Model& m = g_model;
    Page page{"Button Bindings", {}};
    if (m.input_config.empty()) {
        page.rows.push_back({Note("The bindings show once the game is in its folder."), nullptr});
        return page;
    }
    const u32 type = std::min(m.values.mouse.control_type, Game::TypeCount - 1);
    const std::string& layout = m.values.mouse.prompts;
    for (const Game::Function& function : Game::Functions()) {
        std::vector<std::string> inputs;
        if (const std::string photo = PhotoName(function); !photo.empty()) {
            if (const auto bound = m.pad.photo.find(photo); bound != m.pad.photo.end()) {
                for (const auto input : std::views::split(bound->second, ',')) {
                    inputs.emplace_back(input.begin(), input.end());
                }
            }
            page.rows.push_back(
                {Binding(function.label, inputs, !Input::PadBindings::IsHeldAlone(photo), layout),
                 [photo](const std::string& value) {
                     auto& bindings = g_model.pad.photo;
                     if (!value.empty()) {
                         if (!Input::PadBindings::IsPhotoBinding(photo, value)) {
                             return;
                         }
                         for (auto& [other, bound] : bindings) {
                             if (other != photo && bound == value) {
                                 bound.clear();
                             }
                         }
                     }
                     bindings[photo] = value;
                 }});
            continue;
        }
        const std::string_view button = GameButton(function, type);
        if (button.empty()) {
            continue;
        }
        if (const auto bound = m.pad.buttons.find(button);
            bound != m.pad.buttons.end() && !bound->second.empty()) {
            inputs.push_back(bound->second);
        }
        for (const std::string_view paddle : Input::PadBindings::Paddles()) {
            if (const auto bound = m.pad.paddles.find(paddle);
                bound != m.pad.paddles.end() && bound->second == button) {
                inputs.emplace_back(paddle);
            }
        }
        page.rows.push_back({Binding(function.label, inputs, false, layout),
                             [button = std::string(button)](const std::string& value) {
                                 PadBindings& pad = g_model.pad;
                                 if (value.empty()) {
                                     pad.buttons[button].clear();
                                     std::erase_if(pad.paddles, [&](const auto& paddle) {
                                         return paddle.second == button;
                                     });
                                     return;
                                 }
                                 if (!Input::PadBindings::IsPadInput(value)) {
                                     return;
                                 }
                                 for (auto& [other, bound] : pad.buttons) {
                                     if (other != button && bound == value) {
                                         bound.clear();
                                     }
                                 }
                                 pad.buttons[button] = value;
                             }});
    }
    page.rows.push_back({Button("Reset Bindings", ""),
                         [](const std::string&) { g_model.pad = DefaultPadBindings(); }});
    return page;
}

// The on screen controls, which the game's own panel changes too (OnScreenControls.java). Edit
// Layout opens the screen's editor on the layout the row holds, and sends the layout it made.
Page OnScreenPage() {
    const Settings::OnScreen& screen = g_model.values.on_screen;
    const Settings::OnScreen fallback;
    Page page{"On Screen Controls", {}};
    page.rows.push_back({Switch("On Screen Controls", screen.on), [](const std::string& value) {
                             g_model.values.on_screen.on = On(value);
                         }});
    const int size_low = static_cast<int>(Settings::OnScreenSizeLow);
    const int size_high = static_cast<int>(Settings::OnScreenSizeHigh);
    page.rows.push_back({Slider("Button Size", size_low, size_high, static_cast<int>(screen.size),
                                static_cast<int>(fallback.size), "%"),
                         [size_low, size_high](const std::string& value) {
                             g_model.values.on_screen.size =
                                 static_cast<u32>(std::clamp(Number(value), size_low, size_high));
                         }});
    const int opacity_low = static_cast<int>(Settings::OnScreenOpacityLow);
    page.rows.push_back({Slider("Opacity", opacity_low, 100, static_cast<int>(screen.opacity),
                                static_cast<int>(fallback.opacity), "%"),
                         [opacity_low](const std::string& value) {
                             g_model.values.on_screen.opacity =
                                 static_cast<u32>(std::clamp(Number(value), opacity_low, 100));
                         }});
    const int hide_high = static_cast<int>(Settings::OnScreenHideHigh);
    json hide = Slider("Hide After", 0, hide_high, static_cast<int>(screen.hide_after),
                       static_cast<int>(fallback.hide_after), " s");
    hide["zero"] = "Never";
    page.rows.push_back({std::move(hide), [hide_high](const std::string& value) {
                             g_model.values.on_screen.hide_after =
                                 static_cast<u32>(std::clamp(Number(value), 0, hide_high));
                         }});
    json edit = Button("Edit Layout", "layout");
    edit["layout"] = screen.layout;
    edit["size"] = screen.size;
    page.rows.push_back({std::move(edit), [](const std::string& value) {
                             g_model.values.on_screen.layout = value;
                         }});
    page.rows.push_back({Button("Reset Layout", ""),
                         [](const std::string&) { g_model.values.on_screen.layout.clear(); }});
    return page;
}

Page GeneralPage() {
    Model& m = g_model;
    Page page{"General", {}};
    const std::span<const int> languages = Language::Listed();
    std::vector<std::string> names;
    int language = 0;
    for (size_t i = 0; i < languages.size(); i++) {
        names.push_back(Language::Name(languages[i]));
        if (languages[i] == CoreSettings.GetConsoleLanguage()) {
            language = static_cast<int>(i);
        }
    }
    page.rows.push_back({Choice("Language", names, language, static_cast<int>(names.size())),
                         [](const std::string& value) {
                             const std::span<const int> listed = Language::Listed();
                             const int picked = Number(value);
                             if (picked >= 0 && picked < static_cast<int>(listed.size())) {
                                 CoreSettings.SetConsoleLanguage(listed[picked]);
                             }
                         }});
    page.rows.push_back({Slider("Volume", 0, MaxVolume, CoreSettings.GetVolumeSlider(),
                                GeneralSettings{}.volume_slider.value, "%"),
                         [](const std::string& value) {
                             CoreSettings.SetVolumeSlider(std::clamp(Number(value), 0, MaxVolume));
                         }});
    page.rows.push_back(
        {Switch("Show Trophy Pop-ups", !CoreSettings.IsTrophyPopupDisabled()),
         [](const std::string& value) { CoreSettings.SetTrophyPopupDisabled(!On(value)); }});
    page.rows.push_back(
        {Switch("Enable DLC Entitlements", m.values.game.dlc_entitlements),
         [](const std::string& value) { g_model.values.game.dlc_entitlements = On(value); }});
    page.rows.push_back(
        {Switch("Halloween Photo Items", m.values.game.halloween_items),
         [](const std::string& value) { g_model.values.game.halloween_items = On(value); }});
    return page;
}

Page OnlinePage() {
    Model& m = g_model;
    Page page{"Online", {}};
    page.rows.push_back(
        {Note("Sign up for shadNet: " + std::string(GamePatches::ShadNetSignUp)), nullptr});
    if (m.player == nullptr) {
        page.rows.push_back({Note("There is no user to sign in."), nullptr});
        return page;
    }
    page.rows.push_back({Text("Online ID", m.online_id, false),
                         [](const std::string& value) { g_model.online_id = value; }});
    page.rows.push_back({Text("Password", m.password, true),
                         [](const std::string& value) { g_model.password = value; }});
    return page;
}

bool ExtraOn(const GamePatches::Extra& extra) {
    const std::map<std::string, bool>& chosen = g_model.values.game.extras;
    const auto found = chosen.find(extra.name);
    return found != chosen.end() ? found->second : extra.listed_on;
}

void SetExtra(const GamePatches::Extra& extra, bool on) {
    std::map<std::string, bool>& extras = g_model.values.game.extras;
    if (on == extra.listed_on) {
        extras.erase(extra.name);
    } else {
        extras[extra.name] = on;
    }
}

// The desktop's Cheats & Extras list: a switch for each patch of the patch file that it lists, on
// as the file has it until the player changes it. The settings keep only the choices that differ.
// A patch with others under it (their Parent names it) does all they do, as on the desktop: its
// switch is on while it or all of them are and turns them all, and a button below it shows or
// hides their switches, with how many are on. One of them turned off while it is on leaves it off
// and the others on; all of them on turn it on instead.
Page ExtrasPage() {
    Page page{"Cheats & Extras", {}};
    const std::vector<GamePatches::Extra> extras = GamePatches::Extras();
    for (size_t i = 0; i < extras.size(); ++i) {
        const GamePatches::Extra& extra = extras[i];
        // A switch under one listed above it shows below that one's button.
        if (std::ranges::any_of(extras.begin(), extras.begin() + i,
                                [&extra](const GamePatches::Extra& above) {
                                    return !extra.parent.empty() && above.name == extra.parent;
                                })) {
            continue;
        }
        std::vector<GamePatches::Extra> under;
        for (size_t j = i + 1; j < extras.size(); ++j) {
            if (extras[j].parent == extra.name) {
                under.push_back(extras[j]);
            }
        }
        if (under.empty()) {
            page.rows.push_back(
                {Switch(extra.name, ExtraOn(extra)),
                 [extra](const std::string& value) { SetExtra(extra, On(value)); }});
            continue;
        }
        const size_t on = ExtraOn(extra)
                              ? under.size()
                              : static_cast<size_t>(std::ranges::count_if(under, ExtraOn));
        page.rows.push_back(
            {Switch(extra.name, on == under.size()), [extra, under](const std::string& value) {
                 SetExtra(extra, On(value));
                 for (const GamePatches::Extra& one : under) {
                     SetExtra(one, false);
                 }
             }});
        const bool open = g_model.open_extras.contains(extra.name);
        page.rows.push_back({Button((open ? "Hide Each (" : "Show Each (") + std::to_string(on) +
                                        " of " + std::to_string(under.size()) + " On)",
                                    ""),
                             [name = extra.name](const std::string&) {
                                 if (g_model.open_extras.erase(name) == 0) {
                                     g_model.open_extras.insert(name);
                                 }
                             }});
        if (!open) {
            continue;
        }
        for (const GamePatches::Extra& one : under) {
            page.rows.push_back({Switch(one.name, ExtraOn(extra) || ExtraOn(one)),
                                 [extra, under, one](const std::string& value) {
                                     if (ExtraOn(extra)) {
                                         SetExtra(extra, false);
                                         for (const GamePatches::Extra& other : under) {
                                             SetExtra(other, other.name != one.name || On(value));
                                         }
                                     } else {
                                         SetExtra(one, On(value));
                                     }
                                     if (std::ranges::all_of(under, ExtraOn)) {
                                         SetExtra(extra, true);
                                         for (const GamePatches::Extra& other : under) {
                                             SetExtra(other, false);
                                         }
                                     }
                                 }});
        }
    }
    return page;
}

// The game's folder: the app's own unless the player picked another.
std::filesystem::path GameFolder() {
    const std::filesystem::path chosen = CoreSettings.GetGameDirectory();
    return chosen.empty() ? Common::FS::GetExecutableDirectory() : chosen;
}

// The game's folder, as the desktop's Paths tab sets it, and the user folder. The screen sends a
// picked game folder's path after the player let the app read it, and keeps the user folder
// itself (UserFolder.java): it moves the files to a picked one as the app starts again.
Page PathsPage() {
    Model& m = g_model;
    Page page{"Paths", {}};
    const std::filesystem::path chosen = CoreSettings.GetGameDirectory();
    const std::filesystem::path folder = GameFolder();
    page.rows.push_back({Heading("Game Folder"), nullptr});
    page.rows.push_back({Note(Common::FS::PathToUTF8String(folder)), nullptr});
    page.rows.push_back({Note(GameCheck::HoldsGame(folder)
                                  ? "Gravity Rush 2 is in this folder."
                                  : "No game or update was found in this folder. Copy the game "
                                    "dump and its 1.11 update into it."),
                         nullptr});
    if (!m.folder_refusal.empty()) {
        page.rows.push_back({Note(m.folder_refusal), nullptr});
    }
    page.rows.push_back(
        {Button("Choose Folder...", "folder"), [](const std::string& value) {
             const std::filesystem::path picked{value};
             if (!GameCheck::HoldsGame(picked)) {
                 g_model.folder_refusal = "No game or update was found in " + value + ".";
                 return;
             }
             g_model.folder_refusal.clear();
             // No folder stands for the app's own.
             CoreSettings.SetGameDirectory(
                 picked == Common::FS::GetExecutableDirectory() ? std::filesystem::path{} : picked);
         }});
    if (!chosen.empty()) {
        page.rows.push_back({Button("Use the App's Folder", ""), [](const std::string&) {
                                 g_model.folder_refusal.clear();
                                 CoreSettings.SetGameDirectory(std::filesystem::path{});
                             }});
    }
    page.rows.push_back({Heading("Userdata Folder"), nullptr});
    page.rows.push_back(
        {Note(Common::FS::PathToUTF8String(Common::FS::GetUserPath(Common::FS::PathType::UserDir))),
         nullptr});
    page.rows.push_back({Button("Choose Folder...", "user_folder"), nullptr});
    // The screen shows the folder in the phone's file app.
    json logs = Button("Open Log Folder", "open_folder");
    logs["path"] =
        Common::FS::PathToUTF8String(Common::FS::GetUserPath(Common::FS::PathType::LogDir));
    page.rows.push_back({std::move(logs), nullptr});
    const std::string& library = Core::Recompiled::Library();
    if (!library.empty()) {
        page.rows.push_back({Heading("Recompiled Libraries"), nullptr});
        std::error_code error;
        page.rows.push_back(
            {Note(std::filesystem::exists(library, error)
                      ? "In place: " + library
                      : "Missing: " + library + "\nA desktop makes them from the game."),
             nullptr});
    }
    return page;
}

std::vector<Page> Pages() {
    return {DisplayPage(), GraphicsPage(), ControllerPage(), BindingsPage(), OnScreenPage(),
            GeneralPage(), OnlinePage(),   ExtrasPage(),     PathsPage()};
}

json Shown(const std::vector<Page>& pages) {
    json shown = json::array();
    for (const Page& page : pages) {
        json rows = json::array();
        for (const Row& row : page.rows) {
            rows.push_back(row.shown);
        }
        shown.push_back({{"title", page.title}, {"rows", std::move(rows)}});
    }
    return shown;
}

Deadzones DefaultDeadzones() {
    Deadzones deadzones{};
    for (size_t axis = 0; axis < Axes.size(); axis++) {
        deadzones[axis] = Axes[axis].fallback;
    }
    return deadzones;
}

// Reads the settings as the game will: config.json, the users and the game's input config.
void Open() {
    Model& m = g_model;
    CoreSettings.Load();
    UserSettings.Load();
    Core::Recompiled::Configure();
    GraphicsMenu::SetTurnip(TurnipLoads());
    m.values = Settings::Get();
    const std::string title =
        CoreSettings.IsUseUnifiedInputConfig() ? "default" : GameCheck::DumpTitleId();
    m.input_config = title.empty() ? std::filesystem::path{} : Input::GetInputConfigFile(title);
    m.deadzones = m.input_config.empty() ? DefaultDeadzones() : ReadDeadzones(m.input_config);
    m.saved_deadzones = m.deadzones;
    m.pad = m.input_config.empty() ? DefaultPadBindings() : ReadPadBindings(m.input_config);
    m.saved_pad = m.pad;
    UserManager& users = UserManagement;
    m.player = users.GetUserByPlayerIndex(1);
    if (m.player == nullptr && !users.GetUsers().user.empty()) {
        m.player = &users.GetUsers().user.front();
    }
    if (m.player != nullptr) {
        m.online_id = m.player->shadnet_npid;
        m.password = m.player->shadnet_password;
    }
    m.open = true;
}

// Everything but the online account and the folders, as the desktop's Defaults button.
void SetDefaults() {
    Model& m = g_model;
    const bool pass_times = m.values.graphics.pass_times;
    m.values.display = {};
    m.values.game = {};
    m.values.graphics = {};
    m.values.graphics.pass_times = pass_times;
    m.values.mouse = {};
    m.values.on_screen = {};
    CoreSettings.SetVolumeSlider(GeneralSettings{}.volume_slider.value);
    CoreSettings.SetConsoleLanguage(GeneralSettings{}.console_language.value);
    CoreSettings.SetTrophyPopupDisabled(GeneralSettings{}.trophy_popup_disabled.value);
    for (const Toggle& toggle : Toggles) {
        (CoreSettings.*toggle.set)(toggle.fallback, false);
    }
    CoreSettings.SetGyroDeadzone(InputSettings{}.gyro_deadzone.value, false);
    m.deadzones = DefaultDeadzones();
    m.pad = DefaultPadBindings();
}

bool Save() {
    Model& m = g_model;
    bool saved = Settings::Set(m.values);
    saved = CoreSettings.Save() && saved;
    if (!m.input_config.empty() && m.deadzones != m.saved_deadzones) {
        if (SaveConfigLines(m.input_config, DeadzoneLines(m.deadzones))) {
            m.saved_deadzones = m.deadzones;
        } else {
            saved = false;
        }
    }
    const bool pad_changed = m.pad.buttons != m.saved_pad.buttons ||
                             m.pad.paddles != m.saved_pad.paddles ||
                             m.pad.photo != m.saved_pad.photo;
    if (!m.input_config.empty() && pad_changed) {
        if (SavePadBindings(m.input_config, m.pad)) {
            m.saved_pad = m.pad;
        } else {
            saved = false;
        }
    }
    if (m.player != nullptr) {
        m.player->shadnet_npid = m.online_id;
        m.player->shadnet_password = m.password;
        m.player->shadnet_enabled = !m.online_id.empty() && !m.password.empty();
        UserSettings.Save();
    }
    return saved;
}

std::string Utf8(JNIEnv* env, jbyteArray bytes) {
    std::string text(static_cast<size_t>(env->GetArrayLength(bytes)), '\0');
    env->GetByteArrayRegion(bytes, 0, static_cast<jsize>(text.size()),
                            reinterpret_cast<jbyte*>(text.data()));
    return text;
}

jbyteArray Bytes(JNIEnv* env, const std::string& text) {
    jbyteArray bytes = env->NewByteArray(static_cast<jsize>(text.size()));
    env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(text.size()),
                            reinterpret_cast<const jbyte*>(text.data()));
    return bytes;
}

// The pages as the screen takes them, or null when they could not be made.
jbyteArray Answer(JNIEnv* env, const std::function<void()>& before) {
    try {
        if (!g_model.open) {
            Open();
        }
        before();
        return Bytes(env, Shown(Pages()).dump());
    } catch (const std::exception& e) {
        LOG_ERROR(Frontend, "GR2port launcher: {}", e.what());
        return nullptr;
    }
}

} // namespace

} // namespace Gr2Port::Launcher

using namespace Gr2Port::Launcher;

extern "C" JNIEXPORT jbyteArray JNICALL
Java_io_github_junminlee2004_gr2port_LauncherActivity_nativePages(JNIEnv* env, jclass) {
    return Answer(env, [] {});
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_io_github_junminlee2004_gr2port_LauncherActivity_nativeChange(JNIEnv* env, jclass, jint page,
                                                                   jint row, jbyteArray value) {
    const std::string text = Utf8(env, value);
    return Answer(env, [page, row, &text] {
        std::vector<Page> pages = Pages();
        if (page >= 0 && page < static_cast<jint>(pages.size()) && row >= 0 &&
            row < static_cast<jint>(pages[page].rows.size()) && pages[page].rows[row].change) {
            pages[page].rows[row].change(text);
        }
    });
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_io_github_junminlee2004_gr2port_LauncherActivity_nativeDefaults(JNIEnv* env, jclass) {
    return Answer(env, [] { SetDefaults(); });
}

// Whether the game's folder holds the game, which the screen asks for as it starts when it does
// not.
extern "C" JNIEXPORT jboolean JNICALL
Java_io_github_junminlee2004_gr2port_LauncherActivity_nativeHoldsGame(JNIEnv*, jclass) {
    try {
        if (!g_model.open) {
            Open();
        }
        return Gr2Port::GameCheck::HoldsGame(GameFolder()) ? JNI_TRUE : JNI_FALSE;
    } catch (const std::exception& e) {
        LOG_ERROR(Frontend, "GR2port launcher: {}", e.what());
        return JNI_FALSE;
    }
}

// This build's commit, by which the updater tells whether a release is ahead of it.
extern "C" JNIEXPORT jbyteArray JNICALL
Java_io_github_junminlee2004_gr2port_LauncherActivity_nativeBuild(JNIEnv* env, jclass) {
    return Bytes(env, Common::g_scm_rev);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_io_github_junminlee2004_gr2port_LauncherActivity_nativeSave(JNIEnv*, jclass) {
    try {
        return !g_model.open || Save() ? JNI_TRUE : JNI_FALSE;
    } catch (const std::exception& e) {
        LOG_ERROR(Frontend, "GR2port launcher: {}", e.what());
        return JNI_FALSE;
    }
}
