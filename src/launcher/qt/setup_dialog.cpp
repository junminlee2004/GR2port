// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QFileDialog>
#include <QFrame>
#include <QGroupBox>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QProgressDialog>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSlider>
#include <QTabBar>
#include <QTimer>
#include <QTreeWidget>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_init.h>

#include "common/path_util.h"
#include "common/types.h"
#include "core/core_settings.h"
#include "core/game_check/dump_reference.h"
#include "core/game_check/game_check.h"
#include "core/game_check/game_patches.h"
#include "core/game_check/trophy_list.h"
#include "core/language/language.h"
#include "core/prompt_packs/prompt_packs.h"
#include "core/user_settings.h"
#include "input/input_handler.h"
#include "input/selected_pad.h"
#include "launcher/audio_devices.h"
#include "launcher/input_config.h"
#include "launcher/qt/art.h"
#include "launcher/qt/avatar.h"
#include "launcher/qt/displays.h"
#include "launcher/qt/key_bindings.h"
#include "launcher/qt/pad_test_dialog.h"
#include "launcher/qt/setup_dialog.h"
#include "launcher/qt/style.h"
#include "launcher/qt/text.h"
#include "launcher/qt/trophy_viewer.h"
#include "launcher/qt/video_card.h"
#include "launcher/save_import.h"

#include "graphics/gr2port/settings.h"

namespace Gr2Port::Launcher {

namespace {

// A rectangle by its edges; the right and bottom edges lie outside it.
struct Area {
    int left;
    int top;
    int right;
    int bottom;
};

// Pixels at 96 DPI in the dialog's client area, as in the Windows launcher, which measured them
// from Rise of the Tomb Raider's Setup dialog. Each page's controls sit PageDrop lower than the
// Windows launcher's, about 2 mm further from the tabs, and the window is as much taller.
constexpr int PageDrop = 8;
constexpr int ClientWidth = 602;
constexpr int ClientHeight = 461 + PageDrop;
constexpr int BannerHeight = 50;
constexpr Area TabArea{9, 59, 595, 434 + PageDrop};
constexpr int CheckLeft = 198;
constexpr int CheckWidth = 220;
constexpr int CheckHeight = 17;
constexpr int FullscreenTop = 88;
constexpr int ExclusiveTop = 111;
constexpr int LabelLeft = 18;
constexpr int LabelWidth = 170;
constexpr int ComboLeft = 198;
constexpr int ComboWidth = 225;
constexpr int ComboHeight = 22;
// The rows a combo box's list shows, as the Windows launcher's 240 pixel lists do.
constexpr int ComboListRows = 14;
// Below the pages; Place drops them by PageDrop with the pages' bottom.
constexpr Area DefaultsButton{10, 437, 143, 459};
constexpr Area OkButton{433, 437, 506, 459};
constexpr Area CancelButton{514, 437, 587, 459};

enum Page : size_t {
    DisplayPage,
    GraphicsPage,
    ControllerPage,
    MousePage,
    DlcPage,
    OnlinePage,
    TrophiesPage,
    ExtrasPage,
    PathsPage,
    PageCount,
};

// A tab bar draws a single ampersand as an underline.
constexpr std::array<std::string_view, PageCount> PageNames{
    "Display",  "Graphics",         "Controller", "Mouse && Keyboard", "DLC", "Online",
    "Trophies", "Cheats && Extras", "Paths"};

// The Cheats & Extras tab: the screenshots' section above the list of extras.
constexpr Area ScreenshotGroup{18, 88, 577, 136};
constexpr int ScreenshotPopupTop = 109;
constexpr Area ExtrasList{18, 144, 577, 424};
constexpr int OnlineIdTop = 121;
constexpr int PasswordTop = 150;
constexpr int AvatarTop = 192;
constexpr Area AvatarChooseButton{338, 252, 448, 274};
// More Settings below the profile picture's note, closed at first. Open, it shows the proxy's
// group below it and the page scrolls down to OnlineMoreBottom.
constexpr Area MoreSettingsButton{18, 356, 218, 379};
constexpr Area ProxyGroup{18, 388, 577, 565};
constexpr int ProxyHostTop = 410;
constexpr int ProxyPortTop = 439;
constexpr int ProxyUsernameTop = 468;
constexpr int ProxyPasswordTop = 497;
constexpr int ProxyPortWidth = 70;
constexpr int ProxyNoteTop = 527;
constexpr int ProxyNoteHeight = 32;
constexpr int OnlineMoreBottom = 573;

// The Paths tab: the game's folder, and the user folder's two modes with the folder of each.
constexpr Area GameFolderGroup{18, 88, 577, 146};
constexpr int GameFolderTop = 111;
constexpr Area BrowseButton{477, 110, 565, 133};
constexpr Area UserFolderGroup{18, 156, 577, 258};
constexpr int PortableTop = 177;
constexpr int GlobalTop = 219;
constexpr int FolderPathInset = 18;
constexpr int FolderPathDrop = 18;
constexpr int PathsNoteTop = 262;
constexpr Area ImportSaveButton{18, 281, 288, 304};
// The whole read of the game's archives below them: its button with a note beside it, then a
// line for each archive, which a timer keeps up with the read.
constexpr Area VerifyGroup{18, 310, 577, 424};
constexpr Area VerifyButton{30, 329, 210, 352};
constexpr int VerifyNoteLeft = 218;
constexpr int VerifyNoteTop = 327;
constexpr int VerifyRowTop = 360;
constexpr size_t VerifyRows = 4;
constexpr int VerifyTimerMs = 200;
constexpr int VerifyBarSteps = 100;

// The Controller tab: GR2Launcher's controller settings in two columns of group boxes.
constexpr Area ControllerGroup{18, 88, 290, 280};
constexpr Area ActivePadGroup{300, 88, 577, 154};
constexpr Area DefaultPadGroup{300, 160, 577, 280};
constexpr Area SetDefaultPadButton{312, 220, 565, 243};
constexpr Area RemoveDefaultPadButton{312, 249, 565, 272};
constexpr int GroupInset = 12;
constexpr int ToggleTop = 108;
constexpr int ToggleStep = 18;
constexpr int GyroDeadzoneTop = 234;
constexpr int PadTop = 108;
constexpr int PadIdTop = 134;
constexpr int DefaultPadNameTop = 180;
constexpr int DefaultPadIdTop = 198;
constexpr int InfoHeight = 15;
constexpr int SliderTop = 16;
constexpr int SliderHeight = 26;
constexpr int SliderOverhang = 6;
constexpr int SliderValueWidth = 36;
// The value of an HDR slider: Automatic, or nits.
constexpr int NitValueWidth = 110;

struct Toggle {
    std::string_view text;
    bool (CoreSettingsImpl::*get)() const;
    void (CoreSettingsImpl::*set)(bool, bool);
    bool fallback;
};

// GR2Launcher's controller check boxes, the settings they show and those settings' defaults.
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
    Toggle{"Enable Background Controller Input", &CoreSettingsImpl::IsBackgroundControllerInput,
           &CoreSettingsImpl::SetBackgroundControllerInput, false},
};
// The toggles a handheld preset checks.
constexpr size_t GyroSwapToggle = 1;
constexpr size_t GyroYawToggle = 2;

struct Slider {
    std::string_view text;
    int fallback;
    int top;
};

struct Stick {
    std::string_view text;
    Area area;
    std::array<Slider, 2> sliders;
};

// The sticks of the input config's deadzone lines, in the order of AxisNames, with GR2Launcher's
// labels and the defaults of the input config the game writes.
constexpr std::array Sticks{
    Stick{"Left Stick Deadzone",
          {18, 288, 290, 396},
          {Slider{"Min Deadzone (def:25 max:127)", 25, 306},
           Slider{"Max Deadzone (def:127 max:127)", 127, 348}}},
    Stick{"Right Stick Deadzone",
          {300, 288, 577, 396},
          {Slider{"Min Deadzone (def:15 max:127)", 15, 306},
           Slider{"Max Deadzone (def:127 max:127)", 127, 348}}},
};

struct Trigger {
    std::string_view text;
    Area area;
    std::array<Slider, 2> sliders;
};

// The triggers of the input config's deadzone lines, after the sticks in the order of AxisNames. A
// trigger keeps its maximum above its minimum: moving one past the other moves the other with it.
constexpr std::array Triggers{
    Trigger{"Left Trigger Deadzone",
            {18, 402, 290, 510},
            {Slider{"Min Deadzone (def:1 max:126)", 1, 420},
             Slider{"Max Deadzone (def:127 max:127)", 127, 462}}},
    Trigger{"Right Trigger Deadzone",
            {300, 402, 577, 510},
            {Slider{"Min Deadzone (def:1 max:126)", 1, 420},
             Slider{"Max Deadzone (def:127 max:127)", 127, 462}}},
};

// The sensitivity sliders of the System Menu's Camera Configuration page, below the triggers in the
// page's order: the game's own two, then those of the Special Attack's flight and Panther Mode.
// Each shows the page's place, 0 to 100 with 50 for the game's default; its setting holds twice
// that, in percent of the default.
constexpr Area SensitivityGroup{18, 518, 577, 704};
constexpr int SensitivityPlaces = 100;
constexpr int SensitivityStep = 2;

struct Sensitivity {
    std::string_view text;
    int top;
    u32 Settings::Mouse::* setting;
};

constexpr std::array Sensitivities{
    Sensitivity{"Motion Sensitivity", 536, &Settings::Mouse::motion_sensitivity},
    Sensitivity{"Camera Sensitivity", 578, &Settings::Mouse::camera_sensitivity},
    Sensitivity{"Special Attack Camera Sensitivity", 620, &Settings::Mouse::special_attack_camera},
    Sensitivity{"Panther Mode Camera Sensitivity", 662, &Settings::Mouse::panther_camera},
};

// The Mouse && Keyboard tab: each camera's mouse look speeds, in percent of the base speed, then
// the mouse's DPI scale below them. The page scrolls down to MousePageBottom.
constexpr int SpeedLow = 10;
constexpr int SpeedHigh = 300;
constexpr int MouseDpiTop = 226;
constexpr int PromptsTop = 274;
// The Controller tab shows the same setting below the Controller Sensitivity sliders. The page
// scrolls down to ControllerPageBottom.
constexpr int PadPromptsTop = 712;
constexpr int MouseNoteTop = 328;
constexpr int TouchSwipeTop = 384;
constexpr int TouchSwipeNoteTop = 404;
constexpr Area KeyBindingsButton{18, 444, 178, 467};
constexpr Area PadBindingsButton{433, 712, 577, 734};
constexpr Area PadTestButton{433, 740, 577, 762};
constexpr int ControllerPageBottom = 770;
constexpr int MousePageBottom = 475;
constexpr int TrophyPopupsTop = 118;
constexpr Area TrophyViewerButton{18, 146, 178, 169};
// The inputs that open the trophy list in the game: a heading, then the keys' row and the pad
// buttons' row, each with the inputs and their Change and Clear buttons.
constexpr int TrophyListTop = 192;
constexpr int TrophyKeysTop = 214;
constexpr int TrophyButtonsTop = 244;
constexpr int TrophyInputsWidth = 150;
constexpr int TrophyChangeLeft = 356;
constexpr int TrophyChangeWidth = 110;
constexpr int TrophyClearLeft = 472;
constexpr int TrophyClearWidth = 90;

// The button prompts setting's values, in the order of the combo box.
constexpr std::array<std::pair<std::string_view, std::string_view>, 7> PromptChoices{{
    {"Automatic", "auto"},
    {"PlayStation", "playstation"},
    {"Xbox", "xbox"},
    {"Nintendo Switch", "switch"},
    {"Steam Deck", "steamdeck"},
    {"Steam Controller", "steamcontroller"},
    {"Keyboard and Mouse", "keyboard"},
}};

struct Speed {
    std::string_view text;
    int top;
    u32 Settings::Mouse::* setting;
};

struct Camera {
    std::string_view text;
    Area area;
    std::array<Speed, 2> speeds;
};

constexpr std::array Cameras{
    Camera{"On Foot Camera",
           {18, 88, 290, 212},
           {Speed{"Horizontal Sensitivity", 106, &Settings::Mouse::foot_horizontal},
            Speed{"Vertical Sensitivity", 154, &Settings::Mouse::foot_vertical}}},
    Camera{"Gravity Shift Camera",
           {300, 88, 577, 212},
           {Speed{"Horizontal Sensitivity", 106, &Settings::Mouse::shift_horizontal},
            Speed{"Vertical Sensitivity", 154, &Settings::Mouse::shift_vertical}}},
};

struct Pad {
    std::string name;
    std::string guid;
};

// The Display tab's rows, 28 pixels apart below the check boxes, then the upscaler's sharpening,
// frame generation, low latency, the language, the volume, the audio backend, the HDR rows, the
// contrast and the saturation, the GPU Crash Catcher, the audio device rows and the Experimental
// Speedups check box. The page scrolls down to DisplayPageBottom.
constexpr int MonitorTop = 140;
constexpr int ResolutionTop = 168;
constexpr int RefreshTop = 196;
constexpr int VSyncTop = 224;
constexpr int FrameRateTop = 252;
constexpr int AspectTop = 280;
constexpr int RenderSizeTop = 308;
constexpr int DynamicResolutionTop = 336;
constexpr int UpscalerTop = 364;
constexpr int UpscaleQualityTop = 392;
constexpr int UpscaleSharpeningTop = 420;
constexpr int FrameGenerationTop = 468;
constexpr int LowLatencyTop = 496;
constexpr int LanguageTop = 524;
constexpr int VolumeTop = 552;
constexpr int AudioBackendTop = 600;
constexpr int HdrTop = 628;
constexpr int HdrPeakTop = 656;
constexpr int HdrWhiteTop = 704;
constexpr int ContrastTop = 752;
constexpr int SaturationTop = 800;
constexpr int CrashCatcherTop = 848;
constexpr int AudioDeviceTop = 876;
constexpr int PadSpeakerDeviceTop = 904;
constexpr int SpeedupsTop = 934;
constexpr int DisplayPageBottom = 970;

// In the order of Settings::VSync.
constexpr std::array<std::string_view, 3> VSyncNames{"Off", "Double Buffered", "Triple Buffered"};
// Indexed by Settings::Upscaler and Settings::UpscaleQuality.
constexpr std::array<std::string_view, 7> UpscalerChoices{"Off",  "FSR 3.1", "FSR 4", "DLSS",
                                                          "XeSS", "SGSR 2",  "FSR 1"};
constexpr std::array<std::string_view, 5> UpscaleQualityChoices{"Native AA", "Quality", "Balanced",
                                                                "Performance", "Ultra Performance"};
// After Off, the target frame rates in the order of Settings::DynamicResolution.
constexpr std::array<std::string_view, 4> DynamicResolutionTargets{"30", "60", "120", "144"};
// In the order of Settings::LowLatency.
// In the order of Settings::CrashCatcher.
constexpr std::array<std::string_view, 3> CrashCatcherChoices{"Off", "Lite", "Max"};
constexpr std::array<std::string_view, 4> LowLatencyChoices{"Off", "NVIDIA Reflex",
                                                            "AMD Anti-Lag 2", "Universal"};
// Off, then the versions in the order of Settings::FrameGenerationVersion.
constexpr std::array<std::string_view, 4> FrameGenerationChoices{"Off", "Motion Warp", "FSR 3.1.4",
                                                                 "FSR 3.1.6"};

// The upscalers the Upscaler row lists, in the order of UpscalerChoices: those this build offers,
// without XeSS, which runs on Windows alone.
std::vector<Settings::Upscaler> ListedUpscalers() {
    std::vector<Settings::Upscaler> listed;
    for (std::size_t i = 0; i < UpscalerChoices.size(); ++i) {
        const auto upscaler = static_cast<Settings::Upscaler>(i);
        if (Settings::Offered(upscaler) && upscaler != Settings::Upscaler::Xess) {
            listed.push_back(upscaler);
        }
    }
    return listed;
}

// The Graphics tab, after Rise of the Tomb Raider's launcher: the preset at the top, then each
// pass's choice in one column of rows 26 pixels apart, the switches as check boxes on the right
// with the HUD's in a grey box, then the note. The page scrolls to the note's end, down to
// GraphicsPageBottom. The shadows' choices are in the order of ShadowQualities, the fog's in the
// order of Settings::Quality.
constexpr int PresetTop = 88;
constexpr int PassTop = 118;
constexpr int PassStep = 26;
constexpr int SwitchLeft = 372;
constexpr int SwitchWidth = 197;
constexpr int SwitchStep = 20;
// The HUD's box, and its check boxes' inset in it.
constexpr QRect HudBox{QPoint{364, 280}, QPoint{576, 351}};
constexpr int HudInset = 8;
constexpr int GraphicsNoteTop = 524;
constexpr int GraphicsPageBottom = 608;
// The Texture Streaming choices after Auto, in MB. One at least the GPU's memory keeps within the
// driver's budget, as Auto does.
constexpr std::array<u32, 13> TextureStreamingSizes{1024,  1536,  2048,  3072,  4096,  6144, 8192,
                                                    10240, 11264, 12288, 16384, 24576, 32768};
constexpr std::array<std::string_view, 7> ShadowChoices{"Max", "High",   "PS4 Original", "Medium",
                                                        "Low", "Lowest", "Off"};
constexpr std::array ShadowQualities{Settings::Quality::Max,      Settings::Quality::High,
                                     Settings::Quality::Original, Settings::Quality::Medium,
                                     Settings::Quality::Low,      Settings::Quality::Lowest,
                                     Settings::Quality::Off};
constexpr std::array<std::string_view, 3> FogChoices{"PS4 Original", "Medium", "Low"};
constexpr std::array<std::string_view, 2> SwitchChoices{"On", "Off"};
// Ambient occlusion and motion blur offer three qualities each, in the order of their choices.
constexpr std::array<std::string_view, 3> OcclusionChoices{"PS4 Original", "Half Resolution",
                                                           "Off"};
constexpr std::array OcclusionQualities{Settings::Quality::Original, Settings::Quality::Medium,
                                        Settings::Quality::Off};
constexpr std::array<std::string_view, 3> MotionBlurChoices{"PS4 Original", "Low", "Off"};
constexpr std::array MotionBlurQualities{Settings::Quality::Original, Settings::Quality::Low,
                                         Settings::Quality::Off};
constexpr std::array<std::string_view, 2> ParticleChoices{"Full Resolution", "Half Resolution"};
// The most anisotropic filtering samples of each choice; 2 is the game's.
constexpr std::array<std::string_view, 5> AnisotropyChoices{"Off", "2x (PS4)", "4x", "8x", "16x"};
constexpr std::array<u32, 5> AnisotropyLevels{0, 2, 4, 8, 16};
// The near environment's and the characters' detail choices, in the order of
// Settings::DetailLevels, the far environment's in the order of Settings::FarDetailLevels, and the
// game's own among either.
constexpr std::array<std::string_view, 7> DetailChoices{"400%", "200%", "150%", "PS4 Original",
                                                        "75%",  "50%",  "25%"};
constexpr std::array<std::string_view, 4> FarDetailChoices{"400%", "200%", "150%", "PS4 Original"};
constexpr int OwnDetail = 3;
// The field of view's choices, in the order of Settings::FieldOfViewLevels, and the game's own.
constexpr std::array<std::string_view, 15> FieldOfViewChoices{
    "80%",  "85%",  "90%",  "95%",  "PS4 Original", "105%", "110%", "115%",
    "120%", "125%", "130%", "135%", "140%",         "145%", "150%"};
constexpr int OwnFieldOfView = 4;
// The screen shake's choices, in the order of Settings::ScreenShakeLevels, and the game's own.
constexpr std::array<std::string_view, 11> ScreenShakeChoices{
    "Off", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "PS4 Original"};
constexpr int OwnScreenShake = 10;
// The shadow draw distance's choices, in the order of Settings::ShadowDistanceLevels, and the
// game's own.
constexpr std::array<std::string_view, 6> ShadowDistanceChoices{"50%",  "75%",  "PS4 Original",
                                                                "125%", "150%", "200%"};
constexpr int OwnShadowDistance = 2;
// The outlines' choices, in the order of Settings::Outlines.
constexpr std::array<std::string_view, 3> OutlineChoices{"Off", "PS4 Original", "Comic"};

// Labels fit their longest translation.
constexpr int ChoiceLabelWidth = 170;
constexpr int ChoiceLeft = 194;
constexpr int ChoiceWidth = 150;

// English text and the values its {N} markers name, shown in the language in use.
struct Phrase {
    std::string english;
    std::vector<std::string> values;

    Phrase(const char* text) : english{text} {}
    Phrase(std::string_view text) : english{text} {}
    Phrase(std::string text) : english{std::move(text)} {}
    /// Text shown after the translation as it is.
    std::string after;

    Phrase(std::string text, std::vector<std::string> named)
        : english{std::move(text)}, values{std::move(named)} {}

    QString Shown() const {
        return Tr(english, values) + QString::fromStdString(after);
    }
};

// Runs resized each time the watched widget changes size.
class ResizeWatch : public QObject {
public:
    ResizeWatch(QObject* parent, std::function<void()> resized_)
        : QObject{parent}, resized{std::move(resized_)} {}

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Resize) {
            resized();
        }
        return QObject::eventFilter(watched, event);
    }

private:
    std::function<void()> resized;
};

// A label that reports a click, as the profile picture does.
class ClickLabel : public QLabel {
public:
    using QLabel::QLabel;

    std::function<void()> clicked;

protected:
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && clicked &&
            rect().contains(event->position().toPoint())) {
            clicked();
        }
    }
};

struct Dialog {
    const Art* art = nullptr;
    QDialog* window = nullptr;
    Settings::Values values;
    std::vector<Monitor> monitors;
    Modes modes;
    // The audio device rows' choices, by the names the audio backend opens them by.
    std::vector<std::string> audio_devices;
    QTabBar* tab = nullptr;
    std::array<QWidget*, PageCount> pages{};
    std::vector<GamePatches::Extra> extras;
    // What each control and combo box item says in English, so a change of language can show it
    // again.
    std::unordered_map<QWidget*, Phrase> texts;
    std::unordered_map<QComboBox*, std::vector<Phrase>> items;
    // The user on controller port 1, who signs in to shadNet; null when there is none.
    User* player = nullptr;
    // A picture chosen and not saved yet; null for none.
    QImage avatar;
    // SDL's gamepads, started when the Controller tab is first shown, and those connected then.
    bool gamepads_started = false;
    std::vector<Pad> pads;
    // The user picked the gamepad for this run.
    bool pad_picked = false;
    // The default gamepad's GUID as Ok saves it; empty for none.
    std::string default_pad;
    // The input config that holds the stick deadzones and the touch pad swipe switch, and their
    // values in it.
    std::filesystem::path input_config;
    Deadzones deadzones{};
    bool touch_swipe = false;
    // The keys of the game's functions as the Key Bindings dialog left them, to save on Ok.
    std::optional<KeyBindings> key_bindings;
    // The pad buttons as the Button Bindings dialog left them, to save on Ok.
    std::optional<PadBindings> pad_bindings;
    // The global input config, and the inputs of its trophy list hotkeys as it holds them and as
    // the Trophies tab shows them.
    std::filesystem::path global_config;
    TrophyListInputs trophy_list_saved;
    TrophyListInputs trophy_list;
    // Its keyboard hotkeys as it holds them and as the Key Bindings dialog left them.
    HotkeyInputs hotkeys_saved;
    HotkeyInputs hotkeys;
    // The MB of each Texture Streaming choice; 0 for Auto.
    std::vector<u32> texture_streaming;

    QCheckBox* fullscreen = nullptr;
    QCheckBox* exclusive = nullptr;
    QComboBox* monitor = nullptr;
    QLabel* resolution_label = nullptr;
    QComboBox* resolution = nullptr;
    QLabel* refresh_label = nullptr;
    QComboBox* refresh = nullptr;
    QComboBox* vsync = nullptr;
    QComboBox* frame_rate = nullptr;
    QComboBox* aspect = nullptr;
    QLabel* aspect_label = nullptr;
    QComboBox* render_size = nullptr;
    QLabel* dynamic_resolution_label = nullptr;
    QComboBox* dynamic_resolution = nullptr;
    QComboBox* upscaler = nullptr;
    QComboBox* upscale_quality = nullptr;
    QLabel* upscale_quality_label = nullptr;
    QComboBox* frame_generation = nullptr;
    QComboBox* low_latency = nullptr;
    QComboBox* language = nullptr;
    QSlider* upscale_sharpening = nullptr;
    QSlider* volume = nullptr;
    QComboBox* hdr = nullptr;
    QLabel* hdr_peak_label = nullptr;
    QSlider* hdr_peak = nullptr;
    QLabel* hdr_peak_value = nullptr;
    QLabel* hdr_white_label = nullptr;
    QSlider* hdr_white = nullptr;
    QLabel* hdr_white_value = nullptr;
    QSlider* contrast = nullptr;
    QSlider* saturation = nullptr;
    QComboBox* crash_catcher = nullptr;
    QCheckBox* speedups = nullptr;
    QComboBox* audio_backend = nullptr;
    QComboBox* audio_device = nullptr;
    QComboBox* pad_speaker_device = nullptr;
    QComboBox* preset = nullptr;
    QComboBox* field_of_view = nullptr;
    QComboBox* shadows = nullptr;
    QComboBox* fog = nullptr;
    QCheckBox* fog_shadows = nullptr;
    QComboBox* occlusion = nullptr;
    QComboBox* motion_blur = nullptr;
    QCheckBox* antialias = nullptr;
    QCheckBox* bloom = nullptr;
    QComboBox* outlines = nullptr;
    QCheckBox* decals = nullptr;
    QCheckBox* glass_refraction = nullptr;
    QComboBox* particles = nullptr;
    QCheckBox* smoke = nullptr;
    QComboBox* anisotropy = nullptr;
    QComboBox* texture_streaming_list = nullptr;
    QComboBox* far_detail = nullptr;
    QComboBox* near_detail = nullptr;
    QComboBox* character_detail = nullptr;
    QCheckBox* distortion = nullptr;
    QComboBox* screen_shake = nullptr;
    QComboBox* shadow_distance = nullptr;
    QComboBox* object_distance = nullptr;
    QCheckBox* hud_gravity_meter = nullptr;
    QCheckBox* hud_health_bar = nullptr;
    QCheckBox* hud_crosshair = nullptr;
    std::array<QCheckBox*, Toggles.size()> toggles{};
    QSlider* gyro_deadzone = nullptr;
    QComboBox* active_pad = nullptr;
    QLabel* active_pad_id = nullptr;
    QLabel* default_pad_name = nullptr;
    QLabel* default_pad_id = nullptr;
    QPushButton* set_default_pad = nullptr;
    std::array<std::array<QSlider*, 2>, Sticks.size()> deadzone_bars{};
    std::array<std::array<QSlider*, 2>, Triggers.size()> trigger_bars{};
    std::array<QSlider*, Sensitivities.size()> sensitivity_bars{};
    std::array<std::array<QSlider*, 2>, Cameras.size()> speed_bars{};
    QSlider* mouse_dpi = nullptr;
    QComboBox* prompts = nullptr;
    QComboBox* pad_prompts = nullptr;
    QCheckBox* touch_swipe_box = nullptr;
    QCheckBox* trophy_popups = nullptr;
    // The keys' and the pad buttons' inputs of the trophy list.
    std::array<QLabel*, 2> trophy_inputs{};
    QCheckBox* dlc = nullptr;
    QCheckBox* halloween = nullptr;
    QLineEdit* online_id = nullptr;
    QLineEdit* password = nullptr;
    ClickLabel* avatar_picture = nullptr;
    // The Online tab's controls for an account, off when there is no user.
    std::vector<QWidget*> account_controls;
    // More Settings, what it shows, and the Online page's height while it shows them.
    QPushButton* more_settings = nullptr;
    std::vector<QWidget*> more_controls;
    int more_height = 0;
    QLineEdit* proxy_host = nullptr;
    QLineEdit* proxy_port = nullptr;
    QLineEdit* proxy_username = nullptr;
    QLineEdit* proxy_password = nullptr;
    QCheckBox* screenshot_popup = nullptr;
    QTreeWidget* extras_list = nullptr;
    // The row of each of extras.
    std::vector<QTreeWidgetItem*> extra_items;
    QLineEdit* game_folder = nullptr;
    QRadioButton* portable_folder = nullptr;
    QRadioButton* global_folder = nullptr;
    QPushButton* verify = nullptr;
    std::array<QLabel*, VerifyRows> verify_rows{};
    // Ok saved a change of the Paths tab, which the executable takes when it starts.
    bool restart = false;
    // The whole read of the game's archives, while it runs.
    std::unique_ptr<GameCheck::WholeRead> whole_read;
};

void Apply(QWidget* control, const QString& text) {
    if (auto* const label = qobject_cast<QLabel*>(control)) {
        label->setText(text);
    } else if (auto* const button = qobject_cast<QAbstractButton*>(control)) {
        button->setText(text);
    } else if (auto* const group = qobject_cast<QGroupBox*>(control)) {
        group->setTitle(text);
    } else {
        control->setWindowTitle(text);
    }
}

void SetText(Dialog& dialog, QWidget* control, Phrase text) {
    Apply(control, text.Shown());
    dialog.texts.insert_or_assign(control, std::move(text));
}

void AddText(Dialog& dialog, QComboBox* combo, Phrase text) {
    combo->addItem(text.Shown());
    dialog.items[combo].push_back(std::move(text));
}

void ClearItems(Dialog& dialog, QComboBox* combo) {
    combo->clear();
    dialog.items.erase(combo);
}

void Tell(const Dialog& dialog, std::string_view text, std::string_view title) {
    QMessageBox::warning(dialog.window, Tr(title), Tr(text));
}

void ShowAvatar(const Dialog& dialog, const QImage& picture) {
    dialog.avatar_picture->setPixmap(
        Avatar::Preview(picture, Avatar::Side, dialog.window->devicePixelRatioF()));
}

// The Online tab shows player 1's shadNet account and profile picture.
void ShowOnline(Dialog& dialog) {
    UserManager& users = UserManagement;
    dialog.player = users.GetUserByPlayerIndex(1);
    if (dialog.player == nullptr && !users.GetUsers().user.empty()) {
        dialog.player = &users.GetUsers().user.front();
    }
    for (QWidget* const control : dialog.account_controls) {
        control->setEnabled(dialog.player != nullptr);
    }
    if (dialog.player == nullptr) {
        ShowAvatar(dialog, {});
        return;
    }
    dialog.online_id->setText(QString::fromStdString(dialog.player->shadnet_npid));
    dialog.password->setText(QString::fromStdString(dialog.player->shadnet_password));
    ShowAvatar(dialog, Avatar::Make(Avatar::Path(dialog.player->user_id)));
}

// Opens or closes More Settings: its controls show below it and the page grows to hold them.
void ShowMoreSettings(Dialog& dialog, bool open) {
    Phrase text{"More Settings"};
    text.after = open ? " \u25B2" : " \u25BC";
    SetText(dialog, dialog.more_settings, std::move(text));
    for (QWidget* const control : dialog.more_controls) {
        control->setVisible(open);
    }
    dialog.more_settings->parentWidget()->setMinimumHeight(open ? dialog.more_height : 0);
}

bool MoreSettingsOpen(const Dialog& dialog) {
    return dialog.more_controls.front()->isVisibleTo(dialog.more_settings->parentWidget());
}

// The proxy online play connects through. More Settings opens on one that is set.
void ShowProxy(Dialog& dialog, const Settings::Proxy& proxy) {
    dialog.proxy_host->setText(QString::fromStdString(proxy.host));
    dialog.proxy_port->setText(QString::number(proxy.port));
    dialog.proxy_username->setText(QString::fromStdString(proxy.username));
    dialog.proxy_password->setText(QString::fromStdString(proxy.password));
    ShowMoreSettings(dialog, Settings::ProxyOn(proxy));
}

// A port that is none reads as the default one.
Settings::Proxy ReadProxy(const Dialog& dialog) {
    Settings::Proxy proxy;
    proxy.host = dialog.proxy_host->text().toStdString();
    proxy.host.erase(0, proxy.host.find_first_not_of(' '));
    proxy.host.erase(proxy.host.find_last_not_of(' ') + 1);
    if (const int port = dialog.proxy_port->text().toInt(); port >= 1 && port <= 65535) {
        proxy.port = static_cast<u32>(port);
    }
    proxy.username = dialog.proxy_username->text().toStdString();
    proxy.password = dialog.proxy_password->text().toStdString();
    return proxy;
}

void ChooseAvatar(Dialog& dialog) {
    const QString file =
        QFileDialog::getOpenFileName(dialog.window, Tr("Select Profile Picture"), {},
                                     Tr("Images") + QStringLiteral(" (*.png *.jpg *.jpeg *.bmp)"));
    if (file.isEmpty()) {
        return;
    }
    QImage picture = Avatar::Make(std::filesystem::path{file.toStdString()});
    if (picture.isNull()) {
        Tell(dialog, "The image could not be loaded.", "Profile Picture");
        return;
    }
    dialog.avatar = std::move(picture);
    ShowAvatar(dialog, dialog.avatar);
}

// Writes player 1's account to users.json and a newly chosen picture to the user's folder.
void SaveOnline(const Dialog& dialog) {
    if (dialog.player == nullptr) {
        return;
    }
    dialog.player->shadnet_npid = dialog.online_id->text().toStdString();
    dialog.player->shadnet_password = dialog.password->text().toStdString();
    dialog.player->shadnet_enabled =
        !dialog.player->shadnet_npid.empty() && !dialog.player->shadnet_password.empty();
    UserSettings.Save();
    if (!dialog.avatar.isNull() &&
        !Avatar::Save(dialog.avatar, Avatar::Path(dialog.player->user_id))) {
        Tell(dialog, "The profile picture could not be saved.", "Profile Picture");
    }
}

Deadzones DefaultDeadzones() {
    Deadzones deadzones{};
    for (size_t i = 0; i < Sticks.size(); ++i) {
        for (size_t j = 0; j < Sticks[i].sliders.size(); ++j) {
            deadzones[i][j] = Sticks[i].sliders[j].fallback;
        }
    }
    for (size_t i = 0; i < Triggers.size(); ++i) {
        for (size_t j = 0; j < Triggers[i].sliders.size(); ++j) {
            deadzones[FirstTrigger + i][j] = Triggers[i].sliders[j].fallback;
        }
    }
    return deadzones;
}

void ShowDeadzones(const Dialog& dialog, const Deadzones& deadzones) {
    for (size_t i = 0; i < Sticks.size(); ++i) {
        for (size_t j = 0; j < Sticks[i].sliders.size(); ++j) {
            dialog.deadzone_bars[i][j]->setValue(deadzones[i][j]);
        }
    }
    for (size_t i = 0; i < Triggers.size(); ++i) {
        for (size_t j = 0; j < Triggers[i].sliders.size(); ++j) {
            dialog.trigger_bars[i][j]->setValue(deadzones[FirstTrigger + i][j]);
        }
    }
}

Deadzones ShownDeadzones(const Dialog& dialog) {
    Deadzones deadzones{};
    for (size_t i = 0; i < Sticks.size(); ++i) {
        for (size_t j = 0; j < Sticks[i].sliders.size(); ++j) {
            deadzones[i][j] = dialog.deadzone_bars[i][j]->value();
        }
    }
    for (size_t i = 0; i < Triggers.size(); ++i) {
        for (size_t j = 0; j < Triggers[i].sliders.size(); ++j) {
            deadzones[FirstTrigger + i][j] = dialog.trigger_bars[i][j]->value();
        }
    }
    return deadzones;
}

int PromptIndex(std::string_view setting) {
    const auto choice = std::ranges::find(PromptChoices, setting,
                                          &std::pair<std::string_view, std::string_view>::second);
    return choice != PromptChoices.end() ? static_cast<int>(choice - PromptChoices.begin()) : -1;
}

void ShowMouse(const Dialog& dialog, const Settings::Mouse& mouse) {
    const int prompts = std::max(PromptIndex(mouse.prompts), 0);
    dialog.prompts->setCurrentIndex(prompts);
    dialog.pad_prompts->setCurrentIndex(prompts);
    for (size_t i = 0; i < Cameras.size(); ++i) {
        for (size_t j = 0; j < Cameras[i].speeds.size(); ++j) {
            dialog.speed_bars[i][j]->setValue(std::clamp(
                static_cast<int>(mouse.*Cameras[i].speeds[j].setting), SpeedLow, SpeedHigh));
        }
    }
    for (size_t i = 0; i < Sensitivities.size(); ++i) {
        dialog.sensitivity_bars[i]->setValue(
            std::clamp(static_cast<int>(mouse.*Sensitivities[i].setting) / SensitivityStep, 0,
                       SensitivityPlaces));
    }
    dialog.mouse_dpi->setValue(
        static_cast<int>(std::clamp(mouse.dpi, Settings::MouseDpiLow, Settings::MouseDpiHigh)));
}

// The Automatic choice names the prompts it starts the game with, from the pads connected now.
void ShowAutomaticPrompts(Dialog& dialog) {
    const std::string layout = PromptPacks::AutomaticLayout();
    const int choice = PromptIndex(layout == "off" ? "playstation" : std::string_view{layout});
    const std::string_view name = choice >= 0 ? PromptChoices[choice].first : "PlayStation";
    const Phrase text{"Automatic ({0})", {Language::Text(name)}};
    for (QComboBox* const combo : {dialog.prompts, dialog.pad_prompts}) {
        combo->setItemText(0, text.Shown());
        if (auto& items = dialog.items[combo]; !items.empty()) {
            items.front() = text;
        }
    }
}

// The Controller tab's Button Prompts choice: "auto" for Automatic.
std::string PadPromptsChoice(const Dialog& dialog) {
    const int chosen = dialog.pad_prompts->currentIndex();
    return chosen >= 0 && chosen < static_cast<int>(PromptChoices.size())
               ? std::string(PromptChoices[chosen].second)
               : std::string("auto");
}

// The prompts whose names the Button Bindings dialog gives the pad's buttons: the Controller
// tab's Button Prompts choice, PlayStation for the keyboard's.
std::string PadNamesLayout(const Dialog& dialog) {
    std::string layout = PadPromptsChoice(dialog);
    if (layout == "auto") {
        layout = PromptPacks::AutomaticLayout();
    }
    return layout == "keyboard" ? std::string("playstation") : layout;
}

// The Trophies tab's inputs that open the trophy list, with pad buttons named as the button
// prompts show them.
void ShowTrophyList(Dialog& dialog) {
    dialog.trophy_inputs[0]->setText(CombinationText(dialog.trophy_list[0], false, {}));
    dialog.trophy_inputs[1]->setText(
        CombinationText(dialog.trophy_list[1], true, PadNamesLayout(dialog)));
}

Settings::Mouse ReadMouse(const Dialog& dialog) {
    Settings::Mouse mouse = dialog.values.mouse;
    const int prompts = dialog.prompts->currentIndex();
    if (prompts >= 0 && prompts < static_cast<int>(PromptChoices.size())) {
        mouse.prompts = std::string(PromptChoices[prompts].second);
    }
    for (size_t i = 0; i < Cameras.size(); ++i) {
        for (size_t j = 0; j < Cameras[i].speeds.size(); ++j) {
            mouse.*Cameras[i].speeds[j].setting =
                static_cast<u32>(dialog.speed_bars[i][j]->value());
        }
    }
    for (size_t i = 0; i < Sensitivities.size(); ++i) {
        mouse.*Sensitivities[i].setting =
            static_cast<u32>(dialog.sensitivity_bars[i]->value() * SensitivityStep);
    }
    mouse.dpi = static_cast<u32>(dialog.mouse_dpi->value());
    return mouse;
}

// The gamepads connected now, in SDL's order.
std::vector<Pad> ListPads() {
    std::vector<Pad> pads;
    SDL_UpdateJoysticks();
    int count = 0;
    SDL_JoystickID* const ids = SDL_GetGamepads(&count);
    if (ids == nullptr) {
        return pads;
    }
    for (int i = 0; i < count; ++i) {
        pads.push_back({Input::SelectedPad::NameOf(ids[i]), Input::SelectedPad::GuidOf(ids[i])});
    }
    SDL_free(ids);
    return pads;
}

// GR2Launcher shows the last 16 digits of a GUID.
Phrase PadId(std::string_view guid) {
    return {"ID: {0}", {std::string(guid.substr(guid.size() > 16 ? guid.size() - 16 : 0))}};
}

void ShowActivePadId(Dialog& dialog) {
    const int pad = dialog.active_pad->currentIndex();
    const bool listed = pad >= 0 && pad < static_cast<int>(dialog.pads.size());
    SetText(dialog, dialog.active_pad_id, listed ? PadId(dialog.pads[pad].guid) : Phrase{"n/a"});
}

void ShowDefaultPad(Dialog& dialog) {
    const auto pad = std::ranges::find(dialog.pads, dialog.default_pad, &Pad::guid);
    const bool connected = !dialog.default_pad.empty() && pad != dialog.pads.end();
    const Phrase missing =
        dialog.default_pad.empty() ? "No default selected" : "Default controller not connected";
    // A gamepad's name is shown as SDL gives it.
    SetText(dialog, dialog.default_pad_name, connected ? Phrase{"{0}", {pad->name}} : missing);
    SetText(dialog, dialog.default_pad_id, connected ? PadId(pad->guid) : Phrase{"n/a"});
}

// Lists the gamepads again. The one shown stays chosen; at first it is the one player 1 gets.
void ShowPads(Dialog& dialog) {
    if (!dialog.gamepads_started) {
        dialog.gamepads_started = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    }
    const int shown = dialog.active_pad->currentIndex();
    const std::string kept = shown >= 0 && shown < static_cast<int>(dialog.pads.size())
                                 ? dialog.pads[shown].guid
                                 : Input::SelectedPad::Guid();
    dialog.pads = dialog.gamepads_started ? ListPads() : std::vector<Pad>{};
    ClearItems(dialog, dialog.active_pad);
    if (dialog.pads.empty()) {
        AddText(dialog, dialog.active_pad, "No gamepads detected");
    }
    for (size_t i = 0; i < dialog.pads.size(); ++i) {
        AddText(dialog, dialog.active_pad,
                Phrase{"{0}: {1}", {std::to_string(i + 1), dialog.pads[i].name}});
    }
    const auto pad = std::ranges::find(dialog.pads, kept, &Pad::guid);
    dialog.active_pad->setCurrentIndex(
        pad != dialog.pads.end() ? static_cast<int>(pad - dialog.pads.begin()) : 0);
    dialog.set_default_pad->setEnabled(!dialog.pads.empty());
    ShowActivePadId(dialog);
    ShowDefaultPad(dialog);
}

// The Controller tab shows config.json's controller settings and the deadzones of the input
// config the game reads, the Mouse && Keyboard tab that config's touch pad swipe switch, and the
// Trophies tab the global input config's trophy list inputs. The gamepads are listed when the tab
// is shown.
void ShowController(Dialog& dialog) {
    for (size_t i = 0; i < Toggles.size(); ++i) {
        dialog.toggles[i]->setChecked((CoreSettings.*Toggles[i].get)());
    }
    dialog.gyro_deadzone->setValue(CoreSettings.GetGyroDeadzone());
    dialog.trophy_popups->setChecked(!CoreSettings.IsTrophyPopupDisabled());
    dialog.input_config = Input::GetInputConfigFile(
        CoreSettings.IsUseUnifiedInputConfig() ? "default" : GameCheck::TitleId());
    dialog.deadzones = ReadDeadzones(dialog.input_config);
    ShowDeadzones(dialog, dialog.deadzones);
    dialog.touch_swipe = ReadTouchSwipe(dialog.input_config);
    dialog.touch_swipe_box->setChecked(dialog.touch_swipe);
    dialog.global_config = Input::GetInputConfigFile("global");
    dialog.trophy_list_saved = ReadTrophyList(dialog.global_config);
    dialog.trophy_list = dialog.trophy_list_saved;
    dialog.hotkeys_saved = ReadHotkeys(dialog.global_config);
    dialog.hotkeys = dialog.hotkeys_saved;
    dialog.default_pad = CoreSettings.GetDefaultControllerId();
}

// Saves the check boxes, the gyro deadzone and the default gamepad to config.json and the stick
// deadzones and the touch pad swipe switch to the input config. The gamepad picked plays as player
// 1 in this run.
void SaveController(const Dialog& dialog) {
    for (size_t i = 0; i < Toggles.size(); ++i) {
        (CoreSettings.*Toggles[i].set)(dialog.toggles[i]->isChecked(), false);
    }
    CoreSettings.SetGyroDeadzone(dialog.gyro_deadzone->value(), false);
    CoreSettings.SetDefaultControllerId(dialog.default_pad);
    CoreSettings.Save();
    const int pad = dialog.active_pad->currentIndex();
    if (dialog.pad_picked && pad >= 0 && pad < static_cast<int>(dialog.pads.size())) {
        Input::SelectedPad::Set(dialog.pads[pad].guid);
    }
    std::vector<ConfigLine> lines;
    const Deadzones deadzones = ShownDeadzones(dialog);
    if (deadzones != dialog.deadzones) {
        lines = DeadzoneLines(deadzones);
    }
    const bool touch_swipe = dialog.touch_swipe_box->isChecked();
    if (touch_swipe != dialog.touch_swipe) {
        lines.push_back(TouchSwipeLine(touch_swipe));
    }
    if (!lines.empty() && !SaveConfigLines(dialog.input_config, lines)) {
        Tell(dialog, "The input config could not be saved.", "Controller");
    }
}

// Lists Automatic, with the monitor's current size, then the monitor's sizes.
void FillResolutions(Dialog& dialog, const Settings::Display& display) {
    ClearItems(dialog, dialog.resolution);
    AddText(dialog, dialog.resolution,
            Phrase{"Automatic ({0})",
                   {std::to_string(dialog.modes.current_pixel_width) + " x " +
                    std::to_string(dialog.modes.current_pixel_height)}});
    int chosen = 0;
    for (size_t i = 0; i < dialog.modes.sizes.size(); ++i) {
        const Size& size = dialog.modes.sizes[i];
        AddText(dialog, dialog.resolution,
                std::to_string(size.width) + " x " + std::to_string(size.height));
        if (!display.automatic_size && size.width == display.width &&
            size.height == display.height) {
            chosen = 1 + static_cast<int>(i);
        }
    }
    dialog.resolution->setCurrentIndex(chosen);
}

// The index in the monitor's sizes of the size Monitor Resolution shows, or -1 for none.
int ShownMode(const Dialog& dialog) {
    const int shown = dialog.resolution->currentIndex();
    if (shown > 0) {
        return shown - 1;
    }
    const auto current = std::ranges::find_if(dialog.modes.sizes, [&dialog](const Size& size) {
        return size.width == dialog.modes.current_width &&
               size.height == dialog.modes.current_height;
    });
    return shown == 0 && current != dialog.modes.sizes.end()
               ? static_cast<int>(current - dialog.modes.sizes.begin())
               : -1;
}

// A rate of 0 picks the monitor's current rate, or the highest when the size is not current.
void FillRates(Dialog& dialog, u32 rate) {
    ClearItems(dialog, dialog.refresh);
    const int size = ShownMode(dialog);
    if (size < 0) {
        return;
    }
    const std::vector<u32>& rates = dialog.modes.sizes[size].rates;
    int chosen = -1;
    int current = -1;
    for (size_t i = 0; i < rates.size(); ++i) {
        AddText(dialog, dialog.refresh, std::to_string(rates[i]) + " Hz");
        if (rates[i] == rate) {
            chosen = static_cast<int>(i);
        }
        if (rates[i] == dialog.modes.current_rate) {
            current = static_cast<int>(i);
        }
    }
    dialog.refresh->setCurrentIndex(chosen >= 0    ? chosen
                                    : current >= 0 ? current
                                                   : static_cast<int>(rates.size()) - 1);
}

// The rate the Refresh Rate list shows, read from its text; 0 for none.
u32 ShownRate(const Dialog& dialog) {
    return dialog.refresh->currentText().section(QLatin1Char(' '), 0, 0).toUInt();
}

void UpdateEnabled(const Dialog& dialog) {
    const bool fullscreen = dialog.fullscreen->isChecked();
    const bool exclusive = fullscreen && dialog.exclusive->isChecked();
    dialog.exclusive->setEnabled(fullscreen);
    dialog.resolution_label->setEnabled(!fullscreen || exclusive);
    dialog.resolution->setEnabled(!fullscreen || exclusive);
    dialog.refresh_label->setEnabled(exclusive);
    dialog.refresh->setEnabled(exclusive);
    const bool hdr = dialog.hdr->currentIndex() == 0;
    dialog.hdr_peak_label->setEnabled(hdr);
    dialog.hdr_peak->setEnabled(hdr);
    dialog.hdr_peak_value->setEnabled(hdr);
    dialog.hdr_white_label->setEnabled(hdr);
    dialog.hdr_white->setEnabled(hdr);
    dialog.hdr_white_value->setEnabled(hdr);
}

// A switch with others under it is on, with all of them, while its patch is on, and otherwise
// shows theirs: on when all are, partly on when some are.
void ShowExtras(const Dialog& dialog, const Settings::Game& game) {
    const auto on = [&dialog, &game](size_t i) {
        const auto chosen = game.extras.find(dialog.extras[i].name);
        return chosen != game.extras.end() ? chosen->second : dialog.extras[i].listed_on;
    };
    for (size_t i = 0; i < dialog.extras.size(); ++i) {
        if (dialog.extra_items[i]->childCount() == 0) {
            dialog.extra_items[i]->setCheckState(0, on(i) ? Qt::Checked : Qt::Unchecked);
        }
    }
    for (size_t i = 0; i < dialog.extras.size(); ++i) {
        if (dialog.extra_items[i]->childCount() > 0 && on(i)) {
            dialog.extra_items[i]->setCheckState(0, Qt::Checked);
        }
    }
}

void ShowGame(const Dialog& dialog, const Settings::Game& game) {
    const auto rate =
        std::ranges::find(GamePatches::FrameRates, game.frame_rate, &GamePatches::FrameRate::fps);
    dialog.frame_rate->setCurrentIndex(
        rate != GamePatches::FrameRates.end()
            ? static_cast<int>(rate - GamePatches::FrameRates.begin())
            : GamePatches::Ps4FrameRate);
    const auto aspect = std::ranges::find(GamePatches::Aspects, std::string_view{game.aspect},
                                          &GamePatches::Aspect::name);
    dialog.aspect->setCurrentIndex(aspect != GamePatches::Aspects.end()
                                       ? static_cast<int>(aspect - GamePatches::Aspects.begin())
                                       : 0);
    const auto size =
        std::ranges::find(GamePatches::RenderSizes, std::string_view{game.render_size},
                          &GamePatches::RenderSize::name);
    const auto own_size = std::ranges::find(GamePatches::RenderSizes, std::string_view{"1080p"},
                                            &GamePatches::RenderSize::name);
    // The internal choices follow the sizes.
    dialog.render_size->setCurrentIndex(
        static_cast<int>((size != GamePatches::RenderSizes.end() ? size : own_size) -
                         GamePatches::RenderSizes.begin()) +
        (game.render_internal ? static_cast<int>(GamePatches::RenderSizes.size()) : 0));
    dialog.dynamic_resolution->setCurrentIndex(static_cast<int>(game.dynamic_resolution));
    dialog.dlc->setChecked(game.dlc_entitlements);
    dialog.halloween->setChecked(game.halloween_items);
    dialog.screenshot_popup->setChecked(!game.screenshot_popup);
    ShowExtras(dialog, game);
}

// Extras keep only the choices that differ from the patch file's flags. A switch under one that
// is on keeps no choice of its own: the patch above does all it does.
Settings::Game ReadGame(const Dialog& dialog) {
    Settings::Game game = dialog.values.game;
    const int rate = dialog.frame_rate->currentIndex();
    if (rate >= 0 && rate < static_cast<int>(GamePatches::FrameRates.size())) {
        game.frame_rate = GamePatches::FrameRates[rate].fps;
    }
    const int aspect = dialog.aspect->currentIndex();
    if (aspect >= 0 && aspect < static_cast<int>(GamePatches::Aspects.size())) {
        game.aspect = std::string(GamePatches::Aspects[aspect].name);
    }
    const int size = dialog.render_size->currentIndex();
    const int sizes = static_cast<int>(GamePatches::RenderSizes.size());
    if (size >= 0 && size < 2 * sizes) {
        game.render_size = std::string(GamePatches::RenderSizes[size % sizes].name);
        game.render_internal = size >= sizes;
    }
    const int dynamic = dialog.dynamic_resolution->currentIndex();
    if (dynamic >= 0 && dynamic <= static_cast<int>(DynamicResolutionTargets.size())) {
        game.dynamic_resolution = static_cast<Settings::DynamicResolution>(dynamic);
    }
    game.dlc_entitlements = dialog.dlc->isChecked();
    game.halloween_items = dialog.halloween->isChecked();
    game.screenshot_popup = !dialog.screenshot_popup->isChecked();
    game.extras.clear();
    for (size_t i = 0; i < dialog.extras.size(); ++i) {
        const QTreeWidgetItem* const item = dialog.extra_items[i];
        const bool on = item->checkState(0) == Qt::Checked &&
                        (item->parent() == nullptr || item->parent()->checkState(0) != Qt::Checked);
        if (on != dialog.extras[i].listed_on) {
            game.extras.emplace(dialog.extras[i].name, on);
        }
    }
    return game;
}

// Lists each upscaler quality with the size the scene draws at for the aspect, render size and
// upscaler shown, and greys the settings that those leave without effect.
void ShowUpscaleSizes(Dialog& dialog) {
    const Settings::Game game = ReadGame(dialog);
    const GamePatches::Picture picture = GamePatches::PictureOf(game.aspect, game.render_size);
    const std::vector<Settings::Upscaler> upscalers = ListedUpscalers();
    const int shown = dialog.upscaler->currentIndex();
    const Settings::Upscaler upscaler = shown >= 0 && shown < static_cast<int>(upscalers.size())
                                            ? upscalers[static_cast<std::size_t>(shown)]
                                            : Settings::Upscaler::Off;
    const bool round_up = upscaler == Settings::Upscaler::Xess;
    const int selected = dialog.upscale_quality->currentIndex();
    ClearItems(dialog, dialog.upscale_quality);
    for (std::size_t i = 0; i < UpscaleQualityChoices.size(); ++i) {
        const float ratio = Settings::UpscaleRatio(static_cast<Settings::UpscaleQuality>(i));
        Phrase item{UpscaleQualityChoices[i]};
        item.after = " (" + std::to_string(Settings::SceneSize(picture.width, ratio, round_up)) +
                     " x " + std::to_string(Settings::SceneSize(picture.height, ratio, round_up)) +
                     ")";
        AddText(dialog, dialog.upscale_quality, std::move(item));
    }
    dialog.upscale_quality->setCurrentIndex(selected);
    // An internal resolution sets the scene's size itself and takes the monitor's shape; Dynamic
    // Resolution sets the size too.
    const bool quality = Settings::UpscaleQualityAvailable(game);
    dialog.upscale_quality_label->setEnabled(quality);
    dialog.upscale_quality->setEnabled(quality);
    const bool dynamic = Settings::DynamicResolutionAvailable(game);
    dialog.dynamic_resolution_label->setEnabled(dynamic);
    dialog.dynamic_resolution->setEnabled(dynamic);
    dialog.aspect_label->setEnabled(!game.render_internal);
    dialog.aspect->setEnabled(!game.render_internal);
    dialog.antialias->setEnabled(!Settings::ReplacesAntialiasing(upscaler));
}

// The index of value in values, or fallback when it is none of them.
template <typename Value, size_t Count>
int IndexOf(const std::array<Value, Count>& values, Value value, int fallback) {
    const auto found = std::ranges::find(values, value);
    return found != values.end() ? static_cast<int>(found - values.begin()) : fallback;
}

// Sets value to the entry of values that the combo box shows, when it shows one.
template <typename Value, size_t Count>
void ReadChoice(const QComboBox* combo, const std::array<Value, Count>& values, Value& value) {
    const int index = combo->currentIndex();
    if (index >= 0 && index < static_cast<int>(Count)) {
        value = values[index];
    }
}

// A value the choices lack shows as the choice the renderer draws it as.
void ShowGraphics(const Dialog& dialog, const Settings::Graphics& graphics) {
    dialog.shadows->setCurrentIndex(IndexOf(ShadowQualities, graphics.shadows, 2));
    dialog.fog->setCurrentIndex(
        std::min(static_cast<int>(graphics.fog), static_cast<int>(FogChoices.size()) - 1));
    dialog.fog_shadows->setChecked(graphics.fog_shadows);
    dialog.occlusion->setCurrentIndex(IndexOf(OcclusionQualities, graphics.ambient_occlusion, 1));
    dialog.motion_blur->setCurrentIndex(IndexOf(MotionBlurQualities, graphics.motion_blur, 0));
    dialog.antialias->setChecked(graphics.antialiasing);
    dialog.bloom->setChecked(graphics.bloom);
    dialog.outlines->setCurrentIndex(static_cast<int>(graphics.outlines));
    dialog.decals->setChecked(graphics.decals);
    dialog.glass_refraction->setChecked(graphics.glass_refraction);
    dialog.particles->setCurrentIndex(graphics.half_resolution_particles ? 1 : 0);
    dialog.smoke->setChecked(graphics.smoke_and_dust);
    dialog.anisotropy->setCurrentIndex(
        IndexOf(AnisotropyLevels, graphics.anisotropic_filtering, 1));
    dialog.far_detail->setCurrentIndex(
        IndexOf(Settings::FarDetailLevels, graphics.far_environment_detail, OwnDetail));
    dialog.near_detail->setCurrentIndex(
        IndexOf(Settings::DetailLevels, graphics.near_environment_detail, OwnDetail));
    dialog.character_detail->setCurrentIndex(
        IndexOf(Settings::DetailLevels, graphics.character_detail, OwnDetail));
    dialog.distortion->setChecked(graphics.distortion);
}

// The field of view, the screen shake, the shadow and object draw distances, the HUD's parts, the
// upscaler, its quality and its sharpening, frame generation and low latency.
void ShowUpscaler(const Dialog& dialog, const Settings::Graphics& graphics) {
    dialog.field_of_view->setCurrentIndex(
        IndexOf(Settings::FieldOfViewLevels, graphics.field_of_view, OwnFieldOfView));
    dialog.screen_shake->setCurrentIndex(
        IndexOf(Settings::ScreenShakeLevels, graphics.screen_shake, OwnScreenShake));
    dialog.shadow_distance->setCurrentIndex(
        IndexOf(Settings::ShadowDistanceLevels, graphics.shadow_distance, OwnShadowDistance));
    dialog.object_distance->setCurrentIndex(
        IndexOf(Settings::DetailLevels, graphics.object_distance, OwnDetail));
    dialog.hud_gravity_meter->setChecked(graphics.hud_gravity_meter);
    dialog.hud_health_bar->setChecked(graphics.hud_health_bar);
    dialog.hud_crosshair->setChecked(graphics.hud_crosshair);
    const std::vector<Settings::Upscaler> upscalers = ListedUpscalers();
    const auto upscaler = std::ranges::find(upscalers, graphics.upscaler);
    dialog.upscaler->setCurrentIndex(
        upscaler != upscalers.end() ? static_cast<int>(upscaler - upscalers.begin()) : 0);
    dialog.upscale_quality->setCurrentIndex(static_cast<int>(graphics.upscale_quality));
    dialog.upscale_sharpening->setValue(
        static_cast<int>(graphics.upscale_sharpening / Settings::UpscaleSharpeningStep));
    dialog.frame_generation->setCurrentIndex(
        graphics.frame_generation ? 1 + static_cast<int>(graphics.frame_generation_version) : 0);
    dialog.low_latency->setCurrentIndex(static_cast<int>(graphics.low_latency));
}

// The passes as shown, with the preset they and the Display tab's sizes match.
Settings::Graphics ReadGraphics(const Dialog& dialog) {
    Settings::Graphics graphics = dialog.values.graphics;
    ReadChoice(dialog.shadows, ShadowQualities, graphics.shadows);
    const int fog = dialog.fog->currentIndex();
    if (fog >= 0 && fog < static_cast<int>(FogChoices.size())) {
        graphics.fog = static_cast<Settings::Quality>(fog);
    }
    graphics.fog_shadows = dialog.fog_shadows->isChecked();
    ReadChoice(dialog.occlusion, OcclusionQualities, graphics.ambient_occlusion);
    ReadChoice(dialog.motion_blur, MotionBlurQualities, graphics.motion_blur);
    graphics.antialiasing = dialog.antialias->isChecked();
    graphics.bloom = dialog.bloom->isChecked();
    if (const int outlines = dialog.outlines->currentIndex();
        outlines >= 0 && outlines < static_cast<int>(OutlineChoices.size())) {
        graphics.outlines = static_cast<Settings::Outlines>(outlines);
    }
    graphics.decals = dialog.decals->isChecked();
    graphics.glass_refraction = dialog.glass_refraction->isChecked();
    graphics.half_resolution_particles = dialog.particles->currentIndex() == 1;
    graphics.smoke_and_dust = dialog.smoke->isChecked();
    ReadChoice(dialog.anisotropy, AnisotropyLevels, graphics.anisotropic_filtering);
    ReadChoice(dialog.far_detail, Settings::FarDetailLevels, graphics.far_environment_detail);
    ReadChoice(dialog.near_detail, Settings::DetailLevels, graphics.near_environment_detail);
    ReadChoice(dialog.character_detail, Settings::DetailLevels, graphics.character_detail);
    graphics.distortion = dialog.distortion->isChecked();
    ReadChoice(dialog.field_of_view, Settings::FieldOfViewLevels, graphics.field_of_view);
    ReadChoice(dialog.screen_shake, Settings::ScreenShakeLevels, graphics.screen_shake);
    ReadChoice(dialog.shadow_distance, Settings::ShadowDistanceLevels, graphics.shadow_distance);
    ReadChoice(dialog.object_distance, Settings::DetailLevels, graphics.object_distance);
    graphics.hud_gravity_meter = dialog.hud_gravity_meter->isChecked();
    graphics.hud_health_bar = dialog.hud_health_bar->isChecked();
    graphics.hud_crosshair = dialog.hud_crosshair->isChecked();
    const std::vector<Settings::Upscaler> upscalers = ListedUpscalers();
    const int upscaler = dialog.upscaler->currentIndex();
    if (upscaler >= 0 && upscaler < static_cast<int>(upscalers.size())) {
        graphics.upscaler = upscalers[static_cast<std::size_t>(upscaler)];
    }
    const int upscale_quality = dialog.upscale_quality->currentIndex();
    if (upscale_quality >= 0 && upscale_quality < static_cast<int>(UpscaleQualityChoices.size())) {
        graphics.upscale_quality = static_cast<Settings::UpscaleQuality>(upscale_quality);
    }
    graphics.upscale_sharpening =
        static_cast<u32>(dialog.upscale_sharpening->value()) * Settings::UpscaleSharpeningStep;
    // Off keeps the version.
    const int frame_generation = dialog.frame_generation->currentIndex();
    graphics.frame_generation = frame_generation > 0;
    if (graphics.frame_generation &&
        frame_generation < static_cast<int>(FrameGenerationChoices.size())) {
        graphics.frame_generation_version =
            static_cast<Settings::FrameGenerationVersion>(frame_generation - 1);
    }
    const int low_latency = dialog.low_latency->currentIndex();
    if (low_latency >= 0 && low_latency < static_cast<int>(LowLatencyChoices.size())) {
        graphics.low_latency = static_cast<Settings::LowLatency>(low_latency);
    }
    const int texture_streaming = dialog.texture_streaming_list->currentIndex();
    if (texture_streaming >= 0 &&
        texture_streaming < static_cast<int>(dialog.texture_streaming.size())) {
        graphics.texture_streaming_mb = dialog.texture_streaming[texture_streaming];
    }
    graphics.preset = std::string(Settings::MatchPreset(ReadGame(dialog), graphics));
    return graphics;
}

// The preset the choices match, or Custom, the entry after the presets.
void ShowPreset(const Dialog& dialog) {
    const std::string preset = ReadGraphics(dialog).preset;
    const auto found =
        std::ranges::find(Settings::Presets, std::string_view{preset}, &Settings::Preset::key);
    dialog.preset->setCurrentIndex(static_cast<int>(found - Settings::Presets.begin()));
}

void ShowTextureStreaming(const Dialog& dialog, u32 megabytes);

// Shows a preset's passes, texture budget and shadow and object draw distances and, for those
// that set them, its aspect, render size and Dynamic Resolution and its handheld settings.
void ApplyPreset(const Dialog& dialog, int index) {
    if (index < 0 || index >= static_cast<int>(Settings::Presets.size())) {
        return;
    }
    const Settings::Preset& preset = Settings::Presets[index];
    ShowGraphics(dialog, Settings::FromPreset(preset));
    const auto aspect =
        std::ranges::find(GamePatches::Aspects, preset.aspect, &GamePatches::Aspect::name);
    if (aspect != GamePatches::Aspects.end()) {
        dialog.aspect->setCurrentIndex(static_cast<int>(aspect - GamePatches::Aspects.begin()));
    }
    const auto size = std::ranges::find(GamePatches::RenderSizes, preset.render_size,
                                        &GamePatches::RenderSize::name);
    if (size != GamePatches::RenderSizes.end()) {
        dialog.render_size->setCurrentIndex(
            static_cast<int>(size - GamePatches::RenderSizes.begin()));
        dialog.dynamic_resolution->setCurrentIndex(static_cast<int>(preset.dynamic_resolution));
    }
    if (preset.handheld) {
        dialog.vsync->setCurrentIndex(static_cast<int>(Settings::VSync::Off));
        dialog.toggles[GyroSwapToggle]->setChecked(true);
        dialog.toggles[GyroYawToggle]->setChecked(true);
    }
    ShowTextureStreaming(dialog, preset.texture_streaming_mb);
    dialog.shadow_distance->setCurrentIndex(
        IndexOf(Settings::ShadowDistanceLevels, preset.shadow_distance, OwnShadowDistance));
    dialog.object_distance->setCurrentIndex(
        IndexOf(Settings::DetailLevels, preset.object_distance, OwnDetail));
}

// A size in MB as GB with at most one decimal.
std::string Gigabytes(u64 megabytes) {
    const u64 tenths = (megabytes * 10 + 512) / 1024;
    std::string text = std::to_string(tenths / 10);
    if (tenths % 10 != 0) {
        text += "." + std::to_string(tenths % 10);
    }
    return text + " GB";
}

// Auto, naming the GPU and its memory, or for an integrated GPU its share of RAM, then the
// sizes, then saved when it is none of them.
void FillTextureStreaming(Dialog& dialog, u32 saved) {
    const VideoCard card = FindVideoCard();
    Phrase automatic = "Auto";
    if (card.integrated) {
        const u64 share = std::min(card.bytes + card.shared, Settings::RamShare(InstalledRam()));
        automatic = {"Auto ({0} of RAM, {1})", {Gigabytes(share >> 20), card.name}};
    } else if (card.bytes != 0) {
        automatic = {"Auto ({0}, {1})", {Gigabytes(card.bytes >> 20), card.name}};
    }
    dialog.texture_streaming = {0};
    AddText(dialog, dialog.texture_streaming_list, automatic);
    for (const u32 size : TextureStreamingSizes) {
        dialog.texture_streaming.push_back(size);
        AddText(dialog, dialog.texture_streaming_list, Gigabytes(size));
    }
    if (std::ranges::find(dialog.texture_streaming, saved) == dialog.texture_streaming.end()) {
        dialog.texture_streaming.push_back(saved);
        AddText(dialog, dialog.texture_streaming_list, Gigabytes(saved));
    }
}

void ShowTextureStreaming(const Dialog& dialog, u32 megabytes) {
    const auto found = std::ranges::find(dialog.texture_streaming, megabytes);
    dialog.texture_streaming_list->setCurrentIndex(
        found != dialog.texture_streaming.end()
            ? static_cast<int>(found - dialog.texture_streaming.begin())
            : 0);
}

void Show(Dialog& dialog, const Settings::Display& display) {
    dialog.fullscreen->setChecked(display.fullscreen);
    dialog.exclusive->setChecked(display.exclusive);
    int monitor = 0;
    for (size_t i = 0; i < dialog.monitors.size(); ++i) {
        bool chosen = dialog.monitors[i].primary;
        if (display.monitor) {
            const SDL_Point point{display.monitor->x, display.monitor->y};
            chosen = SDL_PointInRect(&point, &dialog.monitors[i].area);
        }
        if (chosen) {
            monitor = static_cast<int>(i);
        }
    }
    dialog.monitor->setCurrentIndex(monitor);
    dialog.modes = dialog.monitors.empty() ? Modes{} : ListModes(dialog.monitors[monitor].id);
    FillResolutions(dialog, display);
    FillRates(dialog, display.refresh_rate);
    dialog.vsync->setCurrentIndex(static_cast<int>(display.vsync));
    dialog.hdr->setCurrentIndex(display.hdr ? 0 : 1);
    dialog.hdr_peak->setValue(Settings::HdrPeakLevels.Choice(display.hdr_peak_nits));
    dialog.hdr_white->setValue(Settings::HdrPaperWhiteLevels.Choice(display.hdr_paper_white_nits));
    dialog.contrast->setValue(Settings::ContrastLevels.Choice(display.contrast));
    dialog.saturation->setValue(Settings::SaturationLevels.Choice(display.saturation));
    dialog.crash_catcher->setCurrentIndex(static_cast<int>(display.gpu_crash_catcher));
    dialog.speedups->setChecked(display.experimental_speedups);
    UpdateEnabled(dialog);
}

// The audio device rows list the backend's devices, each named as the system names it.
void ShowAudioBackend(Dialog& dialog, u32 backend, const AudioDevices::Chosen& chosen) {
    dialog.audio_backend->setCurrentIndex(static_cast<int>(backend));
    dialog.audio_devices = AudioDevices::List(backend, chosen);
    for (QComboBox* const combo : {dialog.audio_device, dialog.pad_speaker_device}) {
        ClearItems(dialog, combo);
        for (const std::string& name : dialog.audio_devices) {
            AddText(dialog, combo,
                    name == AudioDevices::Default ? Phrase{"Default Device"}
                                                  : Phrase{"{0}", {name}});
        }
    }
    const auto index = [&](const std::string& name) {
        return static_cast<int>(std::ranges::find(dialog.audio_devices, name) -
                                dialog.audio_devices.begin());
    };
    dialog.audio_device->setCurrentIndex(index(chosen.main));
    dialog.pad_speaker_device->setCurrentIndex(index(chosen.pad_speaker));
}

// The primary monitor is stored as none, so it follows the primary monitor when that changes.
Settings::Display Read(const Dialog& dialog) {
    Settings::Display display = dialog.values.display;
    display.fullscreen = dialog.fullscreen->isChecked();
    display.exclusive = dialog.exclusive->isChecked();
    const int monitor = dialog.monitor->currentIndex();
    if (monitor >= 0 && monitor < static_cast<int>(dialog.monitors.size())) {
        const Monitor& chosen = dialog.monitors[monitor];
        display.monitor.reset();
        if (!chosen.primary) {
            display.monitor = Settings::Point{chosen.area.x + chosen.area.w / 2,
                                              chosen.area.y + chosen.area.h / 2};
        }
    }
    display.automatic_size = dialog.resolution->currentIndex() == 0;
    const int size = ShownMode(dialog);
    if (size >= 0 && size < static_cast<int>(dialog.modes.sizes.size())) {
        display.width = dialog.modes.sizes[size].width;
        display.height = dialog.modes.sizes[size].height;
    }
    display.refresh_rate = ShownRate(dialog);
    const int vsync = dialog.vsync->currentIndex();
    if (vsync >= 0 && vsync < static_cast<int>(VSyncNames.size())) {
        display.vsync = static_cast<Settings::VSync>(vsync);
    }
    display.hdr = dialog.hdr->currentIndex() == 0;
    display.hdr_peak_nits = Settings::HdrPeakLevels.Nits(dialog.hdr_peak->value());
    display.hdr_paper_white_nits = Settings::HdrPaperWhiteLevels.Nits(dialog.hdr_white->value());
    display.contrast = Settings::ContrastLevels.Percent(dialog.contrast->value());
    display.saturation = Settings::SaturationLevels.Percent(dialog.saturation->value());
    if (const int catcher = dialog.crash_catcher->currentIndex();
        catcher >= 0 && catcher < static_cast<int>(CrashCatcherChoices.size())) {
        display.gpu_crash_catcher = static_cast<Settings::CrashCatcher>(catcher);
    }
    display.experimental_speedups = dialog.speedups->isChecked();
    return display;
}

// Kat's face from the splash, and the logo over the dark scarf beside her.
QPixmap ComposeBanner(const Art& art, int width, int height, qreal ratio) {
    return Art::Render(width, height, ratio, [&](QPainter& painter) {
        constexpr qreal Left = 860.0;
        constexpr qreal Middle = 243.0;
        const qreal full_width = width;
        const qreal full_height = height;
        const qreal part_width = art.SplashWidth() - Left;
        const qreal part_height = part_width * full_height / full_width;
        art.DrawSplash(painter, {0.0, 0.0, full_width, full_height},
                       {Left, Middle - part_height / 2.0, part_width, part_height});
        Art::Fade(painter, {full_width * 0.62, 0.0, full_width * 0.38, full_height}, 150);
        const qreal logo_height = 42.0;
        const qreal logo_width = logo_height * art.LogoAspect();
        art.DrawLogo(painter, {full_width - 10.0 - logo_width,
                               (full_height - logo_height) / 2.0 + 1.0, logo_width, logo_height});
    });
}

// The place in page of a rectangle given in the dialog's client area, PageDrop lower.
QRect Place(const QWidget* page, int left, int top, int width, int height) {
    return {left - page->x(), top + PageDrop - page->y(), width, height};
}

QRect Place(const QWidget* page, const Area& area) {
    return Place(page, area.left, area.top, area.right - area.left, area.bottom - area.top);
}

QLabel* MakeLabel(Dialog& dialog, QWidget* page, const Phrase& text, Qt::Alignment alignment,
                  const QRect& place) {
    auto* const label = new QLabel{page};
    label->setGeometry(place);
    label->setAlignment(alignment);
    if (!text.english.empty()) {
        SetText(dialog, label, text);
    }
    return label;
}

// A note of several lines, which wraps at the page's edge.
QLabel* MakeNote(Dialog& dialog, QWidget* page, const Phrase& text, const QRect& place) {
    QLabel* const note = MakeLabel(dialog, page, text, Qt::AlignLeft | Qt::AlignTop, place);
    note->setWordWrap(true);
    return note;
}

// A link opens in the browser.
QLabel* MakeLink(Dialog& dialog, QWidget* page, const Phrase& text, const QRect& place) {
    QLabel* const link = MakeLabel(dialog, page, text, Qt::AlignLeft | Qt::AlignTop, place);
    link->setTextFormat(Qt::RichText);
    link->setOpenExternalLinks(true);
    link->setFocusPolicy(Qt::TabFocus);
    return link;
}

QCheckBox* MakeCheck(Dialog& dialog, QWidget* page, const Phrase& text, const QRect& place) {
    auto* const check = new QCheckBox{page};
    check->setGeometry(place);
    SetText(dialog, check, text);
    return check;
}

QComboBox* MakeCombo(QWidget* page, const QRect& place) {
    auto* const combo = new QComboBox{page};
    combo->setGeometry(place);
    combo->setMaxVisibleItems(ComboListRows);
    return combo;
}

QGroupBox* MakeGroup(Dialog& dialog, QWidget* page, const Phrase& text, const Area& area) {
    auto* const group = new QGroupBox{page};
    group->setGeometry(Place(page, area));
    SetText(dialog, group, text);
    return group;
}

QPushButton* MakeButton(Dialog& dialog, QWidget* page, const Phrase& text, const Area& area) {
    auto* const button = new QPushButton{page};
    button->setGeometry(Place(page, area));
    button->setAutoDefault(false);
    SetText(dialog, button, text);
    return button;
}

// A label and its combo box in a row, at the Display tab's places.
QComboBox* MakeRow(Dialog& dialog, QWidget* page, const Phrase& text, int top,
                   QLabel** label = nullptr) {
    QLabel* const made = MakeLabel(dialog, page, text, Qt::AlignLeft | Qt::AlignVCenter,
                                   Place(page, LabelLeft, top, LabelWidth, ComboHeight));
    if (label != nullptr) {
        *label = made;
    }
    return MakeCombo(page, Place(page, ComboLeft, top, ComboWidth, ComboHeight));
}

// A slider between left and right with its label above it and its value at the label's right,
// which follows the slider: first plus unit for each of its steps, with suffix after the number.
QSlider* MakeSlider(Dialog& dialog, QWidget* page, const Phrase& text, int left, int right, int top,
                    int low, int high, const QString& suffix, int unit = 1, int first = 0) {
    MakeLabel(dialog, page, text, Qt::AlignLeft | Qt::AlignTop,
              Place(page, left, top, right - SliderValueWidth - left, InfoHeight));
    QLabel* const value =
        MakeLabel(dialog, page, "", Qt::AlignRight | Qt::AlignTop,
                  Place(page, right - SliderValueWidth, top, SliderValueWidth, InfoHeight));
    auto* const bar = new QSlider{Qt::Horizontal, page};
    bar->setGeometry(Place(page, left - SliderOverhang, top + SliderTop,
                           right - left + 2 * SliderOverhang, SliderHeight));
    bar->setRange(low, high);
    const auto show = [value, suffix, unit, first](int position) {
        value->setText(QString::number(first + position * unit) + suffix);
    };
    QObject::connect(bar, &QSlider::valueChanged, value, show);
    show(bar->value());
    return bar;
}

// A Display tab slider of HDR nits, Automatic at its left end and then levels' choices, with its
// label above it and its value at the label's right.
QSlider* MakeNitSlider(Dialog& dialog, QWidget* page, const Phrase& text, int top,
                       const Settings::NitLevels& levels, QLabel** label, QLabel** value) {
    const int right = ComboLeft + ComboWidth;
    *label = MakeLabel(dialog, page, text, Qt::AlignLeft | Qt::AlignTop,
                       Place(page, LabelLeft, top, right - NitValueWidth - LabelLeft, InfoHeight));
    *value = MakeLabel(dialog, page, "", Qt::AlignRight | Qt::AlignTop,
                       Place(page, right - NitValueWidth, top, NitValueWidth, InfoHeight));
    auto* const bar = new QSlider{Qt::Horizontal, page};
    bar->setGeometry(Place(page, LabelLeft - SliderOverhang, top + SliderTop,
                           right - LabelLeft + 2 * SliderOverhang, SliderHeight));
    bar->setRange(0, levels.Count() - 1);
    const auto show = [&dialog, shown = *value, levels](int choice) {
        SetText(dialog, shown,
                choice == 0 ? Phrase{"Automatic"}
                            : Phrase{std::to_string(levels.Nits(choice)) + " nits"});
    };
    QObject::connect(bar, &QSlider::valueChanged, *value, show);
    show(bar->value());
    return bar;
}

// A Display tab slider of levels' choices, with its label above it and its value at the label's
// right.
QSlider* MakePercentSlider(Dialog& dialog, QWidget* page, const Phrase& text, int top,
                           const Settings::PercentLevels& levels) {
    return MakeSlider(dialog, page, text, LabelLeft, ComboLeft + ComboWidth, top, 0,
                      levels.Count() - 1, "%", static_cast<int>(levels.step),
                      static_cast<int>(levels.low));
}

// Shows every text again in the language in use.
// Takes the same share of the space around its name from every tab when a language's names need
// more than the bar's width, which otherwise scrolls the last tabs out of sight.
void FitTabs(QTabBar* tab) {
    const auto lay_out = [tab](int taken) {
        tab->setProperty(TabSpaceTaken, taken);
        // The bar lays its tabs out again when its style changes.
        QEvent change{QEvent::StyleChange};
        QCoreApplication::sendEvent(tab, &change);
    };
    lay_out(0);
    const int needed = tab->sizeHint().width();
    if (needed > tab->width()) {
        lay_out((needed - tab->width() + tab->count() - 1) / tab->count());
    }
}

void Retranslate(Dialog& dialog) {
    for (const auto& [control, text] : dialog.texts) {
        Apply(control, text.Shown());
    }
    for (const auto& [combo, items] : dialog.items) {
        const int selected = combo->currentIndex();
        combo->clear();
        for (const Phrase& item : items) {
            combo->addItem(item.Shown());
        }
        combo->setCurrentIndex(selected);
    }
    for (size_t i = 0; i < PageCount; ++i) {
        dialog.tab->setTabText(static_cast<int>(i), Tr(PageNames[i]));
    }
    FitTabs(dialog.tab);
    ShowAutomaticPrompts(dialog);
    ShowTrophyList(dialog);
}

// Picks a console language in the Language list and shows the texts in it.
void ShowLanguage(Dialog& dialog, int language) {
    const auto listed = Language::Listed();
    const auto found = std::ranges::find(listed, language);
    if (found == listed.end()) {
        return;
    }
    dialog.language->setCurrentIndex(static_cast<int>(found - listed.begin()));
    if (language != Language::Current()) {
        Language::Use(language);
        Retranslate(dialog);
    }
}

void BuildDisplay(Dialog& dialog, QWidget* page) {
    dialog.fullscreen = MakeCheck(dialog, page, "Fullscreen",
                                  Place(page, CheckLeft, FullscreenTop, CheckWidth, CheckHeight));
    dialog.exclusive = MakeCheck(dialog, page, "Exclusive Fullscreen",
                                 Place(page, CheckLeft, ExclusiveTop, CheckWidth, CheckHeight));
    dialog.monitor = MakeRow(dialog, page, "Monitor", MonitorTop);
    dialog.resolution =
        MakeRow(dialog, page, "Monitor Resolution", ResolutionTop, &dialog.resolution_label);
    dialog.refresh = MakeRow(dialog, page, "Refresh Rate", RefreshTop, &dialog.refresh_label);
    dialog.vsync = MakeRow(dialog, page, "VSync", VSyncTop);
    dialog.frame_rate = MakeRow(dialog, page, "FPS Cap", FrameRateTop);
    dialog.aspect = MakeRow(dialog, page, "Aspect Ratio", AspectTop, &dialog.aspect_label);
    dialog.render_size = MakeRow(dialog, page, "Resolution", RenderSizeTop);
    dialog.dynamic_resolution = MakeRow(dialog, page, "Dynamic Resolution", DynamicResolutionTop,
                                        &dialog.dynamic_resolution_label);
    dialog.upscaler = MakeRow(dialog, page, "Upscaler", UpscalerTop);
    dialog.upscale_quality =
        MakeRow(dialog, page, "Upscaler Quality", UpscaleQualityTop, &dialog.upscale_quality_label);
    dialog.upscale_sharpening = MakeSlider(
        dialog, page, "Upscaler Sharpening", LabelLeft, ComboLeft + ComboWidth,
        UpscaleSharpeningTop, 0, static_cast<int>(Settings::UpscaleSharpeningLevels.size()) - 1,
        "%", static_cast<int>(Settings::UpscaleSharpeningStep));
    dialog.frame_generation = MakeRow(dialog, page, "Frame Generation", FrameGenerationTop);
    dialog.low_latency = MakeRow(dialog, page, "Low Latency", LowLatencyTop);
    dialog.language = MakeRow(dialog, page, "Language", LanguageTop);
    dialog.volume = MakeSlider(dialog, page, "Volume", LabelLeft, ComboLeft + ComboWidth, VolumeTop,
                               0, MaxVolume, "%");
    dialog.audio_backend = MakeRow(dialog, page, "Audio Backend", AudioBackendTop);
    dialog.hdr = MakeRow(dialog, page, "HDR", HdrTop);
    dialog.hdr_peak =
        MakeNitSlider(dialog, page, "HDR Peak Brightness", HdrPeakTop, Settings::HdrPeakLevels,
                      &dialog.hdr_peak_label, &dialog.hdr_peak_value);
    dialog.hdr_white =
        MakeNitSlider(dialog, page, "HDR Paper White", HdrWhiteTop, Settings::HdrPaperWhiteLevels,
                      &dialog.hdr_white_label, &dialog.hdr_white_value);
    dialog.contrast =
        MakePercentSlider(dialog, page, "Contrast", ContrastTop, Settings::ContrastLevels);
    dialog.saturation =
        MakePercentSlider(dialog, page, "Saturation", SaturationTop, Settings::SaturationLevels);
    dialog.crash_catcher = MakeRow(dialog, page, "GPU Crash Catcher", CrashCatcherTop);
    dialog.audio_device = MakeRow(dialog, page, "Audio Device", AudioDeviceTop);
    dialog.pad_speaker_device = MakeRow(dialog, page, "DS4 Speaker Device", PadSpeakerDeviceTop);
    dialog.speedups = MakeCheck(dialog, page, "Experimental Speedups",
                                Place(page, CheckLeft, SpeedupsTop, CheckWidth, CheckHeight));
}

// Tab order follows creation: the preset, the column's rows, then the check boxes.
void BuildGraphics(Dialog& dialog, QWidget* page) {
    MakeLabel(dialog, page, "Preset", Qt::AlignLeft | Qt::AlignVCenter,
              Place(page, LabelLeft, PresetTop, ChoiceLabelWidth, ComboHeight));
    dialog.preset = MakeCombo(page, Place(page, ChoiceLeft, PresetTop, ChoiceWidth, ComboHeight));
    int index = 0;
    const auto row = [&](const Phrase& text, std::span<const std::string_view> choices) {
        const int top = PassTop + index++ * PassStep;
        MakeLabel(dialog, page, text, Qt::AlignLeft | Qt::AlignVCenter,
                  Place(page, LabelLeft, top, ChoiceLabelWidth, ComboHeight));
        QComboBox* const combo =
            MakeCombo(page, Place(page, ChoiceLeft, top, ChoiceWidth, ComboHeight));
        for (const std::string_view choice : choices) {
            AddText(dialog, combo, choice);
        }
        return combo;
    };
    dialog.shadows = row("Shadows", ShadowChoices);
    dialog.shadow_distance = row("Shadow Draw Distance", ShadowDistanceChoices);
    dialog.fog = row("Volumetric Fog", FogChoices);
    dialog.occlusion = row("Ambient Occlusion", OcclusionChoices);
    dialog.motion_blur = row("Motion Blur", MotionBlurChoices);
    dialog.outlines = row("Outlines", OutlineChoices);
    dialog.particles = row("Particles", ParticleChoices);
    dialog.anisotropy = row("Anisotropic Filtering", AnisotropyChoices);
    // Its choices come from the GPU.
    dialog.texture_streaming_list = row("Texture Streaming", {});
    FillTextureStreaming(dialog, dialog.values.graphics.texture_streaming_mb);
    dialog.character_detail = row("Character Detail", DetailChoices);
    dialog.far_detail = row("Far Environment LOD Quality", FarDetailChoices);
    dialog.near_detail = row("Near Environment LOD Quality", DetailChoices);
    dialog.object_distance = row("Object Draw Distance", DetailChoices);
    dialog.field_of_view = row("Field of View", FieldOfViewChoices);
    dialog.screen_shake = row("Screen Shake", ScreenShakeChoices);
    int switches = 0;
    const auto check = [&](const Phrase& text) {
        return MakeCheck(
            dialog, page, text,
            Place(page, SwitchLeft, PassTop + switches++ * SwitchStep, SwitchWidth, CheckHeight));
    };
    dialog.antialias = check("Anti-Aliasing");
    dialog.bloom = check("Bloom");
    dialog.fog_shadows = check("Fog Shadows");
    dialog.decals = check("Decals");
    dialog.glass_refraction = check("Glass Refraction");
    dialog.smoke = check("Smoke and Dust");
    dialog.distortion = check("Distortion");
    auto* const hud_box = new QFrame{page};
    // In the grey of the buttons' and tabs' edges, which Fusion draws 140% darker than the window.
    hud_box->setFrameStyle(QFrame::Box | QFrame::Plain);
    QPalette edge = hud_box->palette();
    edge.setColor(QPalette::WindowText, edge.color(QPalette::Window).darker(140));
    hud_box->setPalette(edge);
    hud_box->setGeometry(Place(page, HudBox.left(), HudBox.top(), HudBox.width(), HudBox.height()));
    const auto hud_check = [&](const Phrase& text, int number) {
        return MakeCheck(dialog, page, text,
                         Place(page, SwitchLeft, HudBox.top() + HudInset + number * SwitchStep,
                               SwitchWidth, CheckHeight));
    };
    dialog.hud_gravity_meter = hud_check("HUD Gravity Meter", 0);
    dialog.hud_health_bar = hud_check("HUD Health Bar", 1);
    dialog.hud_crosshair = hud_check("HUD Crosshair", 2);
    MakeNote(dialog, page,
             "Steam Deck also sets Aspect Ratio to 16:10, Resolution to 720p (1280 x 800) "
             "and VSync to Off on the Display tab, and Swap Gyro Yaw/Roll and Invert Gyro Yaw on "
             "the Controller tab. Changing a choice makes the preset Custom. With Texture "
             "Streaming below the GPU's memory, textures keep fewer mip levels: first those not "
             "drawn for a while, then the largest.",
             Place(page, LabelLeft, GraphicsNoteTop, ExtrasList.right - LabelLeft, 5 * InfoHeight));
    for (const Settings::Preset& preset : Settings::Presets) {
        AddText(dialog, dialog.preset, preset.name);
    }
    AddText(dialog, dialog.preset, "Custom");
}

void BuildController(Dialog& dialog, QWidget* page) {
    MakeGroup(dialog, page, "Controller", ControllerGroup);
    for (size_t i = 0; i < Toggles.size(); ++i) {
        const int top = ToggleTop + static_cast<int>(i) * ToggleStep;
        dialog.toggles[i] = MakeCheck(
            dialog, page, Toggles[i].text,
            Place(page, ControllerGroup.left + GroupInset, top,
                  ControllerGroup.right - ControllerGroup.left - 2 * GroupInset, CheckHeight));
    }
    dialog.gyro_deadzone =
        MakeSlider(dialog, page, "Gyro Deadzone", ControllerGroup.left + GroupInset,
                   ControllerGroup.right - GroupInset, GyroDeadzoneTop, 0, MaxGyroDeadzone,
                   QStringLiteral("\u00b0/s"));
    const int pad_left = ActivePadGroup.left + GroupInset;
    const int pad_width = ActivePadGroup.right - GroupInset - pad_left;
    MakeGroup(dialog, page, "Active Gamepad", ActivePadGroup);
    dialog.active_pad = MakeCombo(page, Place(page, pad_left, PadTop, pad_width, ComboHeight));
    dialog.active_pad_id = MakeLabel(dialog, page, "", Qt::AlignLeft | Qt::AlignTop,
                                     Place(page, pad_left, PadIdTop, pad_width, InfoHeight));
    MakeGroup(dialog, page, "Default Gamepad", DefaultPadGroup);
    dialog.default_pad_name =
        MakeLabel(dialog, page, "", Qt::AlignLeft | Qt::AlignTop,
                  Place(page, pad_left, DefaultPadNameTop, pad_width, InfoHeight));
    dialog.default_pad_id =
        MakeLabel(dialog, page, "", Qt::AlignLeft | Qt::AlignTop,
                  Place(page, pad_left, DefaultPadIdTop, pad_width, InfoHeight));
    dialog.set_default_pad =
        MakeButton(dialog, page, "Set Active Gamepad as Default", SetDefaultPadButton);
    QPushButton* const remove_default_pad =
        MakeButton(dialog, page, "Remove Default Gamepad", RemoveDefaultPadButton);
    for (size_t i = 0; i < Sticks.size(); ++i) {
        const Stick& stick = Sticks[i];
        MakeGroup(dialog, page, stick.text, stick.area);
        for (size_t j = 0; j < stick.sliders.size(); ++j) {
            dialog.deadzone_bars[i][j] = MakeSlider(
                dialog, page, stick.sliders[j].text, stick.area.left + GroupInset,
                stick.area.right - GroupInset, stick.sliders[j].top, DeadzoneLow, DeadzoneHigh, {});
        }
    }
    for (size_t i = 0; i < Triggers.size(); ++i) {
        const Trigger& trigger = Triggers[i];
        MakeGroup(dialog, page, trigger.text, trigger.area);
        for (size_t j = 0; j < trigger.sliders.size(); ++j) {
            dialog.trigger_bars[i][j] =
                MakeSlider(dialog, page, trigger.sliders[j].text, trigger.area.left + GroupInset,
                           trigger.area.right - GroupInset, trigger.sliders[j].top,
                           j == 0 ? DeadzoneLow : DeadzoneLow + 1,
                           j == 0 ? TriggerDeadzoneHigh : DeadzoneHigh, {});
        }
        QSlider* const low = dialog.trigger_bars[i][0];
        QSlider* const high = dialog.trigger_bars[i][1];
        QObject::connect(low, &QSlider::valueChanged, high, [high](int value) {
            if (high->value() <= value) {
                high->setValue(value + 1);
            }
        });
        QObject::connect(high, &QSlider::valueChanged, low, [low](int value) {
            if (low->value() >= value) {
                low->setValue(value - 1);
            }
        });
    }
    MakeGroup(dialog, page, "Controller Sensitivity", SensitivityGroup);
    for (size_t i = 0; i < Sensitivities.size(); ++i) {
        dialog.sensitivity_bars[i] = MakeSlider(
            dialog, page, Sensitivities[i].text, SensitivityGroup.left + GroupInset,
            SensitivityGroup.right - GroupInset, Sensitivities[i].top, 0, SensitivityPlaces, {});
    }
    dialog.pad_prompts = MakeRow(dialog, page, "Button Prompts", PadPromptsTop);
    QPushButton* const pad_bindings =
        MakeButton(dialog, page, "Button Bindings...", PadBindingsButton);
    QPushButton* const pad_test =
        MakeButton(dialog, page, "Test Controller Input...", PadTestButton);

    QObject::connect(dialog.active_pad, &QComboBox::activated, dialog.window, [&dialog] {
        dialog.pad_picked = true;
        ShowActivePadId(dialog);
    });
    QObject::connect(pad_bindings, &QPushButton::clicked, dialog.window, [&dialog] {
        const PadBindings buttons =
            dialog.pad_bindings ? *dialog.pad_bindings : ReadPadBindings(dialog.input_config);
        if (auto edited = EditPadBindings(dialog.window, buttons, dialog.values.mouse.control_type,
                                          PadNamesLayout(dialog))) {
            dialog.pad_bindings = std::move(edited);
        }
    });
    // The test starts on the active gamepad, and its sound plays on the Display tab's choices.
    QObject::connect(pad_test, &QPushButton::clicked, dialog.window, [&dialog] {
        const int pad = dialog.active_pad->currentIndex();
        const bool listed = pad >= 0 && pad < static_cast<int>(dialog.pads.size());
        TestPad(dialog.window, listed ? dialog.pads[pad].guid : std::string{},
                PadPromptsChoice(dialog), static_cast<u32>(dialog.audio_backend->currentIndex()),
                dialog.audio_devices[dialog.pad_speaker_device->currentIndex()]);
    });
    QObject::connect(dialog.set_default_pad, &QPushButton::clicked, dialog.window, [&dialog] {
        const int pad = dialog.active_pad->currentIndex();
        if (pad >= 0 && pad < static_cast<int>(dialog.pads.size())) {
            dialog.default_pad = dialog.pads[pad].guid;
            ShowDefaultPad(dialog);
        }
    });
    QObject::connect(remove_default_pad, &QPushButton::clicked, dialog.window, [&dialog] {
        dialog.default_pad.clear();
        ShowDefaultPad(dialog);
    });
}

void BuildMouse(Dialog& dialog, QWidget* page) {
    for (size_t i = 0; i < Cameras.size(); ++i) {
        const Camera& camera = Cameras[i];
        MakeGroup(dialog, page, camera.text, camera.area);
        for (size_t j = 0; j < camera.speeds.size(); ++j) {
            QSlider* const bar =
                MakeSlider(dialog, page, camera.speeds[j].text, camera.area.left + GroupInset,
                           camera.area.right - GroupInset, camera.speeds[j].top, SpeedLow,
                           SpeedHigh, QStringLiteral("%"));
            bar->setPageStep(10);
            dialog.speed_bars[i][j] = bar;
        }
    }
    // In line with the camera groups' sliders above it.
    dialog.mouse_dpi =
        MakeSlider(dialog, page, "Mouse DPI", LabelLeft + GroupInset, ExtrasList.right - GroupInset,
                   MouseDpiTop, static_cast<int>(Settings::MouseDpiLow),
                   static_cast<int>(Settings::MouseDpiHigh), QStringLiteral("%"));
    dialog.mouse_dpi->setPageStep(25);
    dialog.prompts = MakeRow(dialog, page, "Button Prompts", PromptsTop);
    for (QComboBox* const combo : {dialog.prompts, dialog.pad_prompts}) {
        for (const auto& [name, value] : PromptChoices) {
            AddText(dialog, combo, name);
        }
    }
    const int note_width = ExtrasList.right - LabelLeft;
    MakeNote(dialog, page,
             "The mouse turns the camera. The game's Camera Sensitivity option scales both. "
             "Automatic follows the controller of player 1, or the keyboard when none is "
             "connected.",
             Place(page, LabelLeft, MouseNoteTop, note_width, 3 * InfoHeight));
    dialog.touch_swipe_box =
        MakeCheck(dialog, page, "Touchscreen to Touch Pad Swipes",
                  Place(page, LabelLeft, TouchSwipeTop, note_width, CheckHeight));
    MakeNote(dialog, page,
             "Turns off mouse camera control. Touches and left-button drags become touch pad "
             "swipes, and the cursor stays free.",
             Place(page, LabelLeft, TouchSwipeNoteTop, note_width, 2 * InfoHeight));
    QPushButton* const key_bindings =
        MakeButton(dialog, page, "Key Bindings...", KeyBindingsButton);

    // Both tabs show the one button prompts setting.
    QObject::connect(dialog.prompts, &QComboBox::activated, dialog.window, [&dialog](int index) {
        dialog.pad_prompts->setCurrentIndex(index);
        ShowTrophyList(dialog);
    });
    QObject::connect(dialog.pad_prompts, &QComboBox::activated, dialog.window,
                     [&dialog](int index) {
                         dialog.prompts->setCurrentIndex(index);
                         ShowTrophyList(dialog);
                     });
    QObject::connect(key_bindings, &QPushButton::clicked, dialog.window, [&dialog] {
        const KeyBindings keys =
            dialog.key_bindings ? *dialog.key_bindings : ReadKeyBindings(dialog.input_config);
        const PadBindings pad =
            dialog.pad_bindings ? *dialog.pad_bindings : ReadPadBindings(dialog.input_config);
        if (auto edited = EditKeyBindings(dialog.window, keys, dialog.values.mouse.control_type,
                                          pad, dialog.hotkeys, dialog.trophy_list[0])) {
            dialog.key_bindings = std::move(edited);
        }
    });
}

void BuildDlc(Dialog& dialog, QWidget* page) {
    dialog.dlc = MakeCheck(dialog, page, "Enable DLC Entitlements",
                           Place(page, CheckLeft, FullscreenTop, CheckWidth, CheckHeight));
    dialog.halloween = MakeCheck(dialog, page, "Halloween Photo Items",
                                 Place(page, CheckLeft, ExclusiveTop, CheckWidth, CheckHeight));
}

void BuildOnline(Dialog& dialog, QWidget* page) {
    MakeLink(dialog, page,
             Phrase{"Sign up for shadNet: <a href=\"{0}\">{0}</a>",
                    {std::string(GamePatches::ShadNetSignUp)}},
             Place(page, LabelLeft, FullscreenTop, ExtrasList.right - LabelLeft, CheckHeight));
    QLabel* const id_label =
        MakeLabel(dialog, page, "Online ID", Qt::AlignLeft | Qt::AlignVCenter,
                  Place(page, LabelLeft, OnlineIdTop, LabelWidth, ComboHeight));
    dialog.online_id = new QLineEdit{page};
    dialog.online_id->setGeometry(Place(page, ComboLeft, OnlineIdTop, ComboWidth, ComboHeight));
    QLabel* const password_label =
        MakeLabel(dialog, page, "Password", Qt::AlignLeft | Qt::AlignVCenter,
                  Place(page, LabelLeft, PasswordTop, LabelWidth, ComboHeight));
    dialog.password = new QLineEdit{page};
    dialog.password->setGeometry(Place(page, ComboLeft, PasswordTop, ComboWidth, ComboHeight));
    dialog.password->setEchoMode(QLineEdit::Password);
    QLabel* const avatar_label =
        MakeLabel(dialog, page, "Profile Picture", Qt::AlignLeft | Qt::AlignTop,
                  Place(page, LabelLeft, AvatarTop, LabelWidth, CheckHeight));
    dialog.avatar_picture = new ClickLabel{page};
    dialog.avatar_picture->setGeometry(
        Place(page, ComboLeft, AvatarTop, Avatar::Side, Avatar::Side));
    dialog.avatar_picture->clicked = [&dialog] { ChooseAvatar(dialog); };
    QPushButton* const choose = MakeButton(dialog, page, "Choose Picture...", AvatarChooseButton);
    QLabel* const note = MakeLabel(
        dialog, page, "Gravity Rush 2 sends it to its server the next time you sign in to shadNet.",
        Qt::AlignLeft | Qt::AlignTop,
        Place(page, ComboLeft, AvatarTop + Avatar::Side + 10, ExtrasList.right - ComboLeft,
              CheckHeight));
    dialog.account_controls = {id_label,     dialog.online_id,      password_label, dialog.password,
                               avatar_label, dialog.avatar_picture, choose,         note};
    QObject::connect(choose, &QPushButton::clicked, dialog.window,
                     [&dialog] { ChooseAvatar(dialog); });

    dialog.more_settings = MakeButton(dialog, page, "More Settings", MoreSettingsButton);
    dialog.more_height = OnlineMoreBottom + PageDrop - page->y();
    dialog.more_controls.push_back(MakeGroup(dialog, page, "SOCKS5 Proxy", ProxyGroup));
    const int proxy_left = ProxyGroup.left + GroupInset;
    const auto row = [&](std::string_view text, int top, int width) {
        dialog.more_controls.push_back(
            MakeLabel(dialog, page, text, Qt::AlignLeft | Qt::AlignVCenter,
                      Place(page, proxy_left, top, ComboLeft - proxy_left, ComboHeight)));
        auto* const edit = new QLineEdit{page};
        edit->setGeometry(Place(page, ComboLeft, top, width, ComboHeight));
        dialog.more_controls.push_back(edit);
        return edit;
    };
    dialog.proxy_host = row("Host", ProxyHostTop, ComboWidth);
    dialog.proxy_host->setMaxLength(static_cast<int>(Settings::ProxyHostLongest));
    dialog.proxy_port = row("Port", ProxyPortTop, ProxyPortWidth);
    dialog.proxy_port->setValidator(new QIntValidator{1, 65535, dialog.proxy_port});
    dialog.proxy_username = row("Username", ProxyUsernameTop, ComboWidth);
    dialog.proxy_username->setMaxLength(static_cast<int>(Settings::ProxyAccountLongest));
    dialog.proxy_password = row("Password", ProxyPasswordTop, ComboWidth);
    dialog.proxy_password->setMaxLength(static_cast<int>(Settings::ProxyAccountLongest));
    dialog.proxy_password->setEchoMode(QLineEdit::Password);
    dialog.more_controls.push_back(
        MakeNote(dialog, page,
                 "Online play connects through this proxy. Leave Host empty to connect directly.",
                 Place(page, proxy_left, ProxyNoteTop, ProxyGroup.right - GroupInset - proxy_left,
                       ProxyNoteHeight)));
    // The page scrolls to the group once the layout has grown it.
    QObject::connect(dialog.more_settings, &QPushButton::clicked, dialog.window, [&dialog] {
        const bool open = !MoreSettingsOpen(dialog);
        ShowMoreSettings(dialog, open);
        if (open) {
            QTimer::singleShot(0, dialog.window, [&dialog] {
                if (auto* const area = qobject_cast<QScrollArea*>(dialog.pages[OnlinePage])) {
                    area->ensureWidgetVisible(dialog.more_controls.back(), 0, PageDrop);
                }
            });
        }
    });
}

void BuildTrophies(Dialog& dialog, QWidget* page) {
    MakeLink(dialog, page,
             Phrase{"Sign in to <a href=\"{0}\">shadNet Trophies</a> to view your trophies.",
                    {std::string(GamePatches::ShadNetTrophies)}},
             Place(page, LabelLeft, FullscreenTop, ExtrasList.right - LabelLeft, CheckHeight));
    // The game shows a pop-up when the player earns a trophy.
    dialog.trophy_popups =
        MakeCheck(dialog, page, "Show Trophy Pop-ups",
                  Place(page, LabelLeft, TrophyPopupsTop, CheckWidth, CheckHeight));
    QPushButton* const viewer = MakeButton(dialog, page, "View Trophies...", TrophyViewerButton);
    QObject::connect(viewer, &QPushButton::clicked, dialog.window, [&dialog] {
        Trophies::Extract();
        ShowTrophies(dialog.window);
    });
    MakeLabel(dialog, page, "Trophy List in Game", Qt::AlignLeft | Qt::AlignVCenter,
              Place(page, LabelLeft, TrophyListTop, ExtrasList.right - LabelLeft, CheckHeight));
    struct TrophyRow {
        std::string_view label;
        std::string_view change;
        std::string_view clear;
        int top;
    };
    const std::array<TrophyRow, 2> rows{
        TrophyRow{"Keyboard", "Change Key...", "Clear Key", TrophyKeysTop},
        TrophyRow{"Controller", "Change Button...", "Clear Button", TrophyButtonsTop}};
    for (size_t i = 0; i < rows.size(); ++i) {
        const TrophyRow& row = rows[i];
        MakeLabel(dialog, page, row.label, Qt::AlignLeft | Qt::AlignVCenter,
                  Place(page, LabelLeft, row.top, LabelWidth, ComboHeight));
        auto* const inputs = new QLabel{page};
        inputs->setGeometry(Place(page, ComboLeft, row.top, TrophyInputsWidth, ComboHeight));
        inputs->setFrameStyle(QFrame::Panel | QFrame::Sunken);
        inputs->setAlignment(Qt::AlignCenter);
        dialog.trophy_inputs[i] = inputs;
        QPushButton* const change =
            MakeButton(dialog, page, row.change,
                       {TrophyChangeLeft, row.top, TrophyChangeLeft + TrophyChangeWidth,
                        row.top + ComboHeight});
        QPushButton* const clear = MakeButton(
            dialog, page, row.clear,
            {TrophyClearLeft, row.top, TrophyClearLeft + TrophyClearWidth, row.top + ComboHeight});
        const bool pad = i == 1;
        QObject::connect(change, &QPushButton::clicked, dialog.window, [&dialog, pad] {
            std::string inputs = CaptureCombination(dialog.window, Tr("Trophy List in Game"), pad);
            const KeyBindings keys =
                dialog.key_bindings ? *dialog.key_bindings : ReadKeyBindings(dialog.input_config);
            if (const std::string_view owner =
                    pad ? std::string_view{}
                        : InputOwner(inputs, keys, dialog.hotkeys, {}, TrophyListName);
                !owner.empty()) {
                QMessageBox::warning(
                    dialog.window, Tr("Trophies"),
                    Tr("{0} is already used by {1}; {2} keeps its key.",
                       {CombinationText(inputs, false, {}).toStdString(), Tr(owner).toStdString(),
                        Tr("Trophy List in Game").toStdString()}));
            } else if (!inputs.empty()) {
                dialog.trophy_list[pad] = std::move(inputs);
                ShowTrophyList(dialog);
            }
        });
        QObject::connect(clear, &QPushButton::clicked, dialog.window, [&dialog, pad] {
            dialog.trophy_list[pad].clear();
            ShowTrophyList(dialog);
        });
    }
}

void BuildExtras(Dialog& dialog, QWidget* page) {
    MakeGroup(dialog, page, "Screenshots", ScreenshotGroup);
    dialog.screenshot_popup = MakeCheck(
        dialog, page, "Disable F12 Screenshot Popup",
        Place(page, ScreenshotGroup.left + GroupInset, ScreenshotPopupTop,
              ScreenshotGroup.right - ScreenshotGroup.left - 2 * GroupInset, CheckHeight));
    dialog.extras_list = new QTreeWidget{page};
    dialog.extras_list->setGeometry(Place(page, ExtrasList));
    dialog.extras_list->setSelectionMode(QAbstractItemView::SingleSelection);
    dialog.extras_list->setHeaderHidden(true);
    dialog.extras_list->setUniformRowHeights(true);
    // A patch's switch sits under the one its Parent names, closed, when the list has that one
    // above it. A switch with others under it turns them all, and shows partly on while only some
    // of them are on.
    dialog.extra_items.clear();
    for (const GamePatches::Extra& extra : dialog.extras) {
        QTreeWidgetItem* above = nullptr;
        for (size_t i = 0; i < dialog.extra_items.size() && !extra.parent.empty(); ++i) {
            if (dialog.extras[i].name == extra.parent) {
                above = dialog.extra_items[i];
            }
        }
        auto* const item =
            above != nullptr ? new QTreeWidgetItem{above} : new QTreeWidgetItem{dialog.extras_list};
        item->setText(0, QString::fromStdString(extra.name));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(0, Qt::Unchecked);
        dialog.extra_items.push_back(item);
    }
    for (QTreeWidgetItem* const item : dialog.extra_items) {
        if (item->childCount() > 0) {
            item->setFlags(item->flags() | Qt::ItemIsAutoTristate);
        }
    }
}

QString Shown(const std::filesystem::path& path) {
    return QString::fromStdString(Common::FS::PathToUTF8String(path));
}

void ShowPaths(const Dialog& dialog, const std::filesystem::path& game, bool global) {
    dialog.game_folder->setText(Shown(game.empty() ? Common::FS::GetExecutableDirectory() : game));
    (global ? dialog.global_folder : dialog.portable_folder)->setChecked(true);
}

// Shows each archive's line of a whole read: its share read so far, or its answer.
void ShowWholeRead(Dialog& dialog, const std::vector<GameCheck::WholeArchive>& archives) {
    using State = GameCheck::WholeArchive::State;
    for (size_t i = 0; i < archives.size() && i < VerifyRows; ++i) {
        const GameCheck::WholeArchive& archive = archives[i];
        Phrase text{""};
        switch (archive.state) {
        case State::Waiting:
            break;
        case State::Reading:
            text =
                Phrase{"{0}: {1}%",
                       {archive.name,
                        std::to_string(archive.size == 0 ? 0 : archive.read * 100 / archive.size)}};
            break;
        case State::Good:
            text = Phrase{"{0}: good", {archive.name}};
            break;
        case State::Differs:
            text = Phrase{"{0}: differs from a good dump", {archive.name}};
            break;
        case State::NoReference:
            text = Phrase{"{0}: no reference for this title", {archive.name}};
            break;
        case State::Unread:
            text = Phrase{"{0}: could not be read", {archive.name}};
            break;
        }
        SetText(dialog, dialog.verify_rows[i], std::move(text));
    }
}

// Ends the whole read and shows its lines as they stand; an archive the end stops loses its line.
void EndWholeRead(Dialog& dialog) {
    std::vector<GameCheck::WholeArchive> archives = dialog.whole_read->Archives();
    dialog.whole_read.reset();
    for (GameCheck::WholeArchive& archive : archives) {
        if (archive.state == GameCheck::WholeArchive::State::Reading) {
            archive.state = GameCheck::WholeArchive::State::Waiting;
        }
    }
    ShowWholeRead(dialog, archives);
}

// Tells the answers of a whole read that came to its end: the page's lines in a box, as a warning
// when an archive differs from a good dump or could not be read.
void TellWholeRead(const Dialog& dialog, const std::vector<GameCheck::WholeArchive>& archives) {
    using State = GameCheck::WholeArchive::State;
    QStringList lines;
    for (const QLabel* const row : dialog.verify_rows) {
        lines << row->text();
    }
    const bool bad = std::ranges::any_of(archives, [](const GameCheck::WholeArchive& archive) {
        return archive.state == State::Differs || archive.state == State::Unread;
    });
    if (bad) {
        QMessageBox::warning(dialog.window, Tr("Verify Game Files"), lines.join('\n'));
    } else {
        QMessageBox::information(dialog.window, Tr("Verify Game Files"), lines.join('\n'));
    }
}

// The button reads the game's archives whole behind a window with a bar of the bytes read, which
// closes at the read's end; its Cancel ends the read. The page's lines keep each archive's answer.
void VerifyGameFiles(Dialog& dialog) {
    dialog.whole_read = GameCheck::StartWholeRead();
    if (dialog.whole_read == nullptr) {
        return;
    }
    QProgressDialog progress{Tr("Verifying the game's files..."), Tr("Cancel"), 0, VerifyBarSteps,
                             dialog.window};
    progress.setWindowTitle(Tr("Verify Game Files"));
    progress.setFont(DialogFont());
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &progress, [&dialog, &progress] {
        const bool done = dialog.whole_read->Done();
        const std::vector<GameCheck::WholeArchive> archives = dialog.whole_read->Archives();
        ShowWholeRead(dialog, archives);
        progress.setValue(static_cast<int>(GameCheck::ReadShare(archives) * VerifyBarSteps));
        if (done) {
            progress.accept();
        }
    });
    ShowWholeRead(dialog, dialog.whole_read->Archives());
    timer.start(VerifyTimerMs);
    progress.exec();
    timer.stop();
    const bool done = dialog.whole_read->Done();
    const std::vector<GameCheck::WholeArchive> archives = dialog.whole_read->Archives();
    EndWholeRead(dialog);
    if (done) {
        TellWholeRead(dialog, archives);
    }
}

// Asks for a shadPS4 or GR2fork folder and, on the player's word, puts the saves found from it
// in the place of GR2port's, which stay beside them.
void ImportSave(const Dialog& dialog) {
    const QString folder = QFileDialog::getExistingDirectory(
        dialog.window, Tr("Choose your shadPS4 or GR2fork folder"));
    if (folder.isEmpty()) {
        return;
    }
    const std::vector<std::string> titles = GameCheck::TitleIds();
    const std::filesystem::path found =
        FindSaveData(std::filesystem::path{folder.toStdString()}, ShadPs4Folder(), titles);
    const QString title = Tr("Import Save");
    if (found.empty()) {
        QMessageBox::warning(dialog.window, title, Tr("No savedata found."));
        return;
    }
    if (QMessageBox::question(dialog.window, title,
                              Tr("Import save?\n{0}\n\nYour current save folder will be backed up.",
                                 {Common::FS::PathToUTF8String(found)})) != QMessageBox::Yes) {
        return;
    }
    const std::optional<std::filesystem::path> backup =
        ImportSaveData(found, Common::FS::GetUserPath(Common::FS::PathType::SaveDataDir), titles);
    if (!backup) {
        QMessageBox::warning(dialog.window, title,
                             Tr("The save could not be imported. Your saves are unchanged."));
    } else if (backup->empty()) {
        QMessageBox::information(dialog.window, title, Tr("The save was imported."));
    } else {
        QMessageBox::information(dialog.window, title,
                                 Tr("The save was imported. Your earlier saves are in\n{0}",
                                    {Common::FS::PathToUTF8String(*backup)}));
    }
}

void BuildPaths(Dialog& dialog, QWidget* page) {
    const int left = GameFolderGroup.left + GroupInset;
    const int right = GameFolderGroup.right - GroupInset;
    MakeGroup(dialog, page, "Game Folder", GameFolderGroup);
    dialog.game_folder = new QLineEdit{page};
    dialog.game_folder->setGeometry(
        Place(page, left, GameFolderTop, BrowseButton.left - 8 - left, ComboHeight));
    dialog.game_folder->setReadOnly(true);
    QPushButton* const browse = MakeButton(dialog, page, "Browse...", BrowseButton);
    MakeGroup(dialog, page, "User Data Folder", UserFolderGroup);
    // Each mode's folder is under its name, cut in the middle when it is too long for the line.
    const auto make_mode = [&](const Phrase& name, int top, const std::filesystem::path& folder) {
        auto* const mode = new QRadioButton{page};
        mode->setGeometry(Place(page, left, top, right - left, CheckHeight));
        SetText(dialog, mode, name);
        QLabel* const path = MakeLabel(dialog, page, "", Qt::AlignLeft | Qt::AlignTop,
                                       Place(page, left + FolderPathInset, top + FolderPathDrop,
                                             right - left - FolderPathInset, InfoHeight));
        path->setText(
            path->fontMetrics().elidedText(Shown(folder), Qt::ElideMiddle, path->width()));
        path->setToolTip(Shown(folder));
        return mode;
    };
    dialog.portable_folder = make_mode(
        "Portable", PortableTop, Common::FS::GetExecutableDirectory() / Common::FS::PORTABLE_DIR);
    dialog.global_folder = make_mode("Global", GlobalTop, Common::FS::GetGlobalUserFolder());
    MakeNote(dialog, page, "The launcher restarts when Ok saves a change on this tab.",
             Place(page, LabelLeft, PathsNoteTop, right - LabelLeft, InfoHeight));
    QPushButton* const import_save =
        MakeButton(dialog, page, "Import Save from shadPS4 or GR2fork", ImportSaveButton);
    QObject::connect(import_save, &QPushButton::clicked, dialog.window,
                     [&dialog] { ImportSave(dialog); });
    MakeGroup(dialog, page, "Game Files", VerifyGroup);
    dialog.verify = MakeButton(dialog, page, "Verify Game Files", VerifyButton);
    // The button is off for a dump of loose files, whose note says that they are not compared.
    const bool loose_files = GameCheck::LooseFiles();
    dialog.verify->setEnabled(!loose_files);
    MakeNote(dialog, page,
             loose_files ? "A dump of loose files is not compared."
                         : "Reads the game's four archives in full and compares them with a good "
                           "dump. This takes a few minutes.",
             Place(page, VerifyNoteLeft, VerifyNoteTop, right - VerifyNoteLeft, 2 * InfoHeight));
    for (size_t row = 0; row < VerifyRows; ++row) {
        dialog.verify_rows[row] =
            MakeLabel(dialog, page, "", Qt::AlignLeft | Qt::AlignTop,
                      Place(page, left, VerifyRowTop + static_cast<int>(row) * InfoHeight,
                            right - left, InfoHeight));
    }
    QObject::connect(dialog.verify, &QPushButton::clicked, dialog.window,
                     [&dialog] { VerifyGameFiles(dialog); });
    ShowPaths(dialog, CoreSettings.GetGameDirectory(),
              Common::FS::GetUserFolderMode() == Common::FS::UserFolderMode::Global);
    QObject::connect(browse, &QPushButton::clicked, dialog.window, [&dialog] {
        const QString folder = QFileDialog::getExistingDirectory(
            dialog.window, Tr("Choose the folder that holds your game and its update"),
            dialog.game_folder->text());
        if (folder.isEmpty()) {
            return;
        }
        if (!GameCheck::HoldsGame(std::filesystem::path{folder.toStdString()})) {
            QMessageBox::warning(dialog.window, Tr("Game Folder"),
                                 Tr("No game or update was found in\n{0}", {folder.toStdString()}));
            return;
        }
        dialog.game_folder->setText(folder);
    });
}

// Sets the game's folder, which SaveController saves, and asks for the user folder's mode.
// Returns whether either changed.
bool SavePaths(const Dialog& dialog) {
    std::filesystem::path game{dialog.game_folder->text().toStdString()};
    // No folder stands for the executable's.
    if (game == Common::FS::GetExecutableDirectory()) {
        game.clear();
    }
    const bool game_changed = game != CoreSettings.GetGameDirectory();
    if (game_changed) {
        CoreSettings.SetGameDirectory(game);
    }
    const auto mode = dialog.global_folder->isChecked() ? Common::FS::UserFolderMode::Global
                                                        : Common::FS::UserFolderMode::Portable;
    const bool mode_changed = mode != Common::FS::GetUserFolderMode();
    if (mode_changed) {
        Common::FS::RequestUserFolderMode(mode);
    }
    return game_changed || mode_changed;
}

// Ok saves everything the dialog shows.
void Save(Dialog& dialog) {
    dialog.values.display = Read(dialog);
    dialog.values.game = ReadGame(dialog);
    dialog.values.graphics = ReadGraphics(dialog);
    dialog.values.mouse = ReadMouse(dialog);
    dialog.values.proxy = ReadProxy(dialog);
    Settings::Set(dialog.values);
    // The game starts in the language the launcher shows; SaveController saves it, the volume, the
    // audio backend and devices and the trophy pop-ups' switch.
    CoreSettings.SetConsoleLanguage(Language::Current());
    CoreSettings.SetVolumeSlider(dialog.volume->value());
    const u32 audio_backend = static_cast<u32>(dialog.audio_backend->currentIndex());
    CoreSettings.SetAudioBackend(audio_backend);
    AudioDevices::Set(audio_backend,
                      {dialog.audio_devices[dialog.audio_device->currentIndex()],
                       dialog.audio_devices[dialog.pad_speaker_device->currentIndex()]});
    CoreSettings.SetTrophyPopupDisabled(!dialog.trophy_popups->isChecked());
    dialog.restart = SavePaths(dialog);
    SaveOnline(dialog);
    SaveController(dialog);
    if (dialog.key_bindings && !SaveKeyBindings(dialog.input_config, *dialog.key_bindings)) {
        Tell(dialog, "The key bindings could not be saved.", "Key Bindings");
    }
    if (dialog.pad_bindings && !SavePadBindings(dialog.input_config, *dialog.pad_bindings)) {
        Tell(dialog, "The button bindings could not be saved.", "Button Bindings");
    }
    if (dialog.hotkeys != dialog.hotkeys_saved &&
        !SaveConfigLines(dialog.global_config, HotkeyLines(dialog.hotkeys))) {
        Tell(dialog, "The input config could not be saved.", "Key Bindings");
    }
    if (dialog.trophy_list != dialog.trophy_list_saved &&
        !SaveConfigLines(dialog.global_config, TrophyListLines(dialog.trophy_list))) {
        Tell(dialog, "The input config could not be saved.", "Trophies");
    }
}

void SetDefaults(Dialog& dialog) {
    Show(dialog, Settings::Display{});
    dialog.volume->setValue(GeneralSettings{}.volume_slider.value);
    ShowAudioBackend(dialog, AudioSettings{}.audio_backend.value, {});
    ShowGame(dialog, Settings::Game{});
    ShowGraphics(dialog, Settings::Graphics{});
    ShowUpscaler(dialog, Settings::Graphics{});
    ShowUpscaleSizes(dialog);
    ShowTextureStreaming(dialog, Settings::Graphics{}.texture_streaming_mb);
    ShowPreset(dialog);
    for (size_t i = 0; i < Toggles.size(); ++i) {
        dialog.toggles[i]->setChecked(Toggles[i].fallback);
    }
    dialog.gyro_deadzone->setValue(InputSettings{}.gyro_deadzone.value);
    ShowDeadzones(dialog, DefaultDeadzones());
    ShowMouse(dialog, Settings::Mouse{});
    dialog.touch_swipe_box->setChecked(false);
    dialog.trophy_popups->setChecked(!GeneralSettings{}.trophy_popup_disabled.value);
    dialog.key_bindings = DefaultKeyBindings();
    dialog.hotkeys = DefaultHotkeys();
    dialog.pad_bindings = DefaultPadBindings();
    dialog.trophy_list = {std::string(Input::TrophyListKeysDefault),
                          std::string(Input::TrophyListButtonsDefault)};
    ShowTrophyList(dialog);
    ShowLanguage(dialog, GeneralSettings{}.console_language.value);
    ShowPaths(dialog, {}, false);
}

void Build(Dialog& dialog) {
    QDialog* const window = dialog.window;
    // The window stretches down from its built size, up to the height that shows the longest page
    // whole.
    window->setFixedWidth(ClientWidth);
    window->setMinimumHeight(ClientHeight);
    window->resize(ClientWidth, ClientHeight);
    int tallest = ClientHeight;
    window->setFont(DialogFont());
    SetText(dialog, window, "Gravity Rush 2 - Setup");

    auto* const banner = new QLabel{window};
    banner->setGeometry(0, 0, ClientWidth, BannerHeight);
    banner->setPixmap(
        ComposeBanner(*dialog.art, ClientWidth, BannerHeight, window->devicePixelRatioF()));

    // The tabs sit on the frame that holds the pages, as a tab control's do.
    dialog.tab = new QTabBar{window};
    dialog.tab->setExpanding(false);
    dialog.tab->setUsesScrollButtons(true);
    for (const std::string_view name : PageNames) {
        dialog.tab->addTab(Tr(name));
    }
    const int tab_width = TabArea.right - TabArea.left;
    const int tab_height = dialog.tab->sizeHint().height();
    dialog.tab->setGeometry(TabArea.left, TabArea.top, tab_width, tab_height);
    FitTabs(dialog.tab);
    auto* const frame = new QFrame{window};
    frame->setFrameShape(QFrame::StyledPanel);
    frame->setGeometry(TabArea.left, TabArea.top + tab_height - 1, tab_width,
                       TabArea.bottom - TabArea.top - tab_height + 1);
    dialog.tab->raise();
    for (size_t i = 0; i < PageCount; ++i) {
        dialog.pages[i] = new QWidget{window};
        dialog.pages[i]->setGeometry(frame->geometry().adjusted(1, 1, -1, -1));
        dialog.pages[i]->setVisible(i == DisplayPage);
    }

    // Puts the page in a scroll area that scrolls it down to bottom.
    const auto scroll = [&](size_t page, int bottom) {
        auto* const area = new QScrollArea{window};
        area->setGeometry(dialog.pages[page]->geometry());
        area->setFrameShape(QFrame::NoFrame);
        area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area->setWidgetResizable(true);
        dialog.pages[page]->setMinimumHeight(bottom + PageDrop - dialog.pages[page]->y());
        tallest =
            std::max(tallest, ClientHeight + dialog.pages[page]->minimumHeight() - area->height());
        area->setWidget(dialog.pages[page]);
        area->setVisible(page == DisplayPage);
        dialog.pages[page] = area;
    };
    BuildDisplay(dialog, dialog.pages[DisplayPage]);
    scroll(DisplayPage, DisplayPageBottom);
    BuildGraphics(dialog, dialog.pages[GraphicsPage]);
    scroll(GraphicsPage, GraphicsPageBottom);
    BuildController(dialog, dialog.pages[ControllerPage]);
    scroll(ControllerPage, ControllerPageBottom);
    BuildMouse(dialog, dialog.pages[MousePage]);
    scroll(MousePage, MousePageBottom);
    BuildDlc(dialog, dialog.pages[DlcPage]);
    BuildOnline(dialog, dialog.pages[OnlinePage]);
    scroll(OnlinePage, OnlineMoreBottom);
    BuildTrophies(dialog, dialog.pages[TrophiesPage]);
    BuildExtras(dialog, dialog.pages[ExtrasPage]);
    BuildPaths(dialog, dialog.pages[PathsPage]);

    QPushButton* const defaults = MakeButton(dialog, window, "Set To Default", DefaultsButton);
    QPushButton* const ok = MakeButton(dialog, window, "Ok", OkButton);
    QPushButton* const cancel = MakeButton(dialog, window, "Cancel", CancelButton);
    window->setMaximumHeight(tallest);
    // Stretches the frame and the pages down to the window's bottom, with the buttons below them.
    std::array<QRect, PageCount> page_areas;
    for (size_t i = 0; i < PageCount; ++i) {
        page_areas[i] = dialog.pages[i]->geometry();
    }
    const QRect frame_area = frame->geometry();
    const std::array<std::pair<QPushButton*, QRect>, 3> buttons{
        {{defaults, defaults->geometry()}, {ok, ok->geometry()}, {cancel, cancel->geometry()}}};
    window->installEventFilter(new ResizeWatch{
        window, [&dialog, window, frame, frame_area, page_areas, buttons] {
            const int extra = std::max(0, window->height() - ClientHeight);
            frame->setGeometry(frame_area.adjusted(0, 0, 0, extra));
            for (size_t i = 0; i < PageCount; ++i) {
                dialog.pages[i]->setGeometry(page_areas[i].adjusted(0, 0, 0, extra));
            }
            for (const auto& [button, area] : buttons) {
                button->setGeometry(area.translated(0, extra));
            }
        }});

    dialog.monitors = ListMonitors();
    for (const Monitor& monitor : dialog.monitors) {
        AddText(dialog, dialog.monitor, monitor.label);
    }
    for (const std::string_view name : VSyncNames) {
        AddText(dialog, dialog.vsync, name);
    }
    for (const std::string_view name : SwitchChoices) {
        AddText(dialog, dialog.hdr, name);
    }
    for (const std::string_view name : AudioDevices::Backends) {
        AddText(dialog, dialog.audio_backend, Phrase{"{0}", {std::string{name}}});
    }
    for (const GamePatches::FrameRate& rate : GamePatches::FrameRates) {
        AddText(dialog, dialog.frame_rate, std::to_string(rate.fps) + " FPS");
    }
    for (const GamePatches::Aspect& aspect : GamePatches::Aspects) {
        AddText(dialog, dialog.aspect, aspect.name);
    }
    for (const GamePatches::RenderSize& size : GamePatches::RenderSizes) {
        AddText(dialog, dialog.render_size, size.name);
    }
    for (const GamePatches::RenderSize& size : GamePatches::RenderSizes) {
        AddText(dialog, dialog.render_size, Phrase{"{0} - internal", {std::string(size.name)}});
    }
    AddText(dialog, dialog.dynamic_resolution, "Off");
    for (const std::string_view fps : DynamicResolutionTargets) {
        AddText(dialog, dialog.dynamic_resolution, Phrase{"{0} FPS Target", {std::string(fps)}});
    }
    for (const Settings::Upscaler upscaler : ListedUpscalers()) {
        AddText(dialog, dialog.upscaler, UpscalerChoices[static_cast<std::size_t>(upscaler)]);
    }
    for (const std::string_view name : UpscaleQualityChoices) {
        AddText(dialog, dialog.upscale_quality, name);
    }
    // Off, then the versions this build offers. Only the last can be left out, so each row's index
    // stays 1 more than its version.
    for (std::size_t i = 0; i < FrameGenerationChoices.size(); ++i) {
        if (i == 0 || Settings::Offered(static_cast<Settings::FrameGenerationVersion>(i - 1))) {
            AddText(dialog, dialog.frame_generation, FrameGenerationChoices[i]);
        }
    }
    for (const std::string_view name : LowLatencyChoices) {
        AddText(dialog, dialog.low_latency, name);
    }
    for (const std::string_view name : CrashCatcherChoices) {
        AddText(dialog, dialog.crash_catcher, name);
    }
    // Each language is named in itself, whatever the language in use.
    for (const int language : Language::Listed()) {
        AddText(dialog, dialog.language, Phrase{"{0}", {Language::Name(language)}});
    }
    ShowLanguage(dialog, Language::Current());
    Show(dialog, dialog.values.display);
    dialog.volume->setValue(CoreSettings.GetVolumeSlider());
    const u32 audio_backend = AudioDevices::Backend();
    ShowAudioBackend(dialog, audio_backend, AudioDevices::Get(audio_backend));
    ShowGame(dialog, dialog.values.game);
    ShowGraphics(dialog, dialog.values.graphics);
    ShowUpscaler(dialog, dialog.values.graphics);
    ShowUpscaleSizes(dialog);
    ShowTextureStreaming(dialog, dialog.values.graphics.texture_streaming_mb);
    ShowPreset(dialog);
    ShowController(dialog);
    ShowMouse(dialog, dialog.values.mouse);
    ShowTrophyList(dialog);
    ShowOnline(dialog);
    ShowProxy(dialog, dialog.values.proxy);

    QObject::connect(dialog.tab, &QTabBar::currentChanged, window, [&dialog](int shown) {
        if (shown == ControllerPage) {
            ShowPads(dialog);
        }
        if (shown == ControllerPage || shown == MousePage) {
            ShowAutomaticPrompts(dialog);
        }
        for (size_t i = 0; i < PageCount; ++i) {
            dialog.pages[i]->setVisible(static_cast<int>(i) == shown);
        }
    });
    for (QCheckBox* const check : {dialog.fullscreen, dialog.exclusive}) {
        QObject::connect(check, &QCheckBox::clicked, window, [&dialog] { UpdateEnabled(dialog); });
    }
    QObject::connect(dialog.hdr, &QComboBox::activated, window,
                     [&dialog] { UpdateEnabled(dialog); });
    QObject::connect(dialog.audio_backend, &QComboBox::activated, window, [&dialog](int chosen) {
        const u32 backend = static_cast<u32>(chosen);
        ShowAudioBackend(dialog, backend, AudioDevices::Get(backend));
    });
    QObject::connect(dialog.monitor, &QComboBox::activated, window, [&dialog](int monitor) {
        const Settings::Display shown = Read(dialog);
        if (monitor >= 0 && monitor < static_cast<int>(dialog.monitors.size())) {
            dialog.modes = ListModes(dialog.monitors[monitor].id);
        }
        FillResolutions(dialog, shown);
        FillRates(dialog, shown.refresh_rate);
    });
    QObject::connect(dialog.resolution, &QComboBox::activated, window,
                     [&dialog] { FillRates(dialog, ShownRate(dialog)); });
    QObject::connect(dialog.language, &QComboBox::activated, window, [&dialog](int chosen) {
        const auto listed = Language::Listed();
        if (chosen >= 0 && chosen < static_cast<int>(listed.size())) {
            ShowLanguage(dialog, listed[chosen]);
        }
    });
    QObject::connect(dialog.preset, &QComboBox::activated, window, [&dialog](int index) {
        ApplyPreset(dialog, index);
        ShowPreset(dialog);
        ShowUpscaleSizes(dialog);
    });
    for (QComboBox* const combo :
         {dialog.aspect, dialog.render_size, dialog.dynamic_resolution, dialog.upscaler}) {
        QObject::connect(combo, &QComboBox::activated, window,
                         [&dialog] { ShowUpscaleSizes(dialog); });
    }
    for (QCheckBox* const check :
         {dialog.fog_shadows, dialog.antialias, dialog.bloom, dialog.decals,
          dialog.glass_refraction, dialog.smoke, dialog.distortion}) {
        QObject::connect(check, &QCheckBox::clicked, window, [&dialog] { ShowPreset(dialog); });
    }
    for (QComboBox* const combo :
         {dialog.shadows, dialog.fog, dialog.occlusion, dialog.motion_blur, dialog.outlines,
          dialog.particles, dialog.anisotropy, dialog.aspect, dialog.render_size,
          dialog.dynamic_resolution, dialog.texture_streaming_list, dialog.far_detail,
          dialog.near_detail, dialog.character_detail, dialog.shadow_distance,
          dialog.object_distance}) {
        QObject::connect(combo, &QComboBox::activated, window, [&dialog] { ShowPreset(dialog); });
    }
    QObject::connect(defaults, &QPushButton::clicked, window, [&dialog] { SetDefaults(dialog); });
    QObject::connect(ok, &QPushButton::clicked, window, [&dialog] {
        Save(dialog);
        dialog.window->accept();
    });
    QObject::connect(cancel, &QPushButton::clicked, window, &QDialog::reject);
    // Cancel, and closing the window, go back to the saved language.
    QObject::connect(window, &QDialog::rejected, window,
                     [] { Language::Use(CoreSettings.GetConsoleLanguage()); });
    ok->setDefault(true);
    ok->setFocus();
}

} // namespace

bool ShowSetup(QWidget* owner, const Art& art) {
    // The monitors, their modes and the GPU come from SDL, as the game's window finds them.
    const bool video_started = SDL_InitSubSystem(SDL_INIT_VIDEO);
    bool restart = false;
    {
        QDialog window{owner};
        Dialog dialog;
        dialog.art = &art;
        dialog.window = &window;
        dialog.values = Settings::Get();
        dialog.extras = GamePatches::Extras();
        Build(dialog);
        window.exec();
        restart = dialog.restart;
        // The game starts SDL's gamepads again, with its own hints.
        if (dialog.gamepads_started) {
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
    }
    if (video_started) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
    return restart;
}

} // namespace Gr2Port::Launcher
