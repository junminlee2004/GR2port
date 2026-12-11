// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <numbers>
#include <AL/al.h>
#include <AL/alc.h>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_sensor.h>
#include <fmt/format.h>

#include "core/emulator_settings.h"
#include "core/language/language.h"
#include "core/prompt_packs/prompt_packs.h"
#include "input/pad_speaker.h"
#include "input/selected_pad.h"
#include "launcher/audio_devices.h"
#include "launcher/pad_test.h"

namespace Gr2Port::Launcher::PadTest {

struct DeviceSound {
    ~DeviceSound() {
        if (stream != nullptr) {
            SDL_DestroyAudioStream(stream);
        }
        if (context != nullptr) {
            alcMakeContextCurrent(context);
            if (source != 0) {
                alDeleteSources(1, &source);
            }
            if (buffer != 0) {
                alDeleteBuffers(1, &buffer);
            }
            alcMakeContextCurrent(nullptr);
            alcDestroyContext(context);
        }
        if (device != nullptr) {
            alcCloseDevice(device);
        }
    }

    SDL_AudioStream* stream = nullptr;
    ALCdevice* device = nullptr;
    ALCcontext* context = nullptr;
    ALuint source = 0;
    ALuint buffer = 0;
};

namespace {

// In the order of Inputs.
enum Part : size_t {
    Cross,
    Circle,
    Square,
    Triangle,
    L1,
    R1,
    L2,
    R2,
    L3,
    R3,
    Options,
    Back,
    PadUp,
    PadDown,
    PadLeft,
    PadRight,
    LeftPaddleHigh,
    RightPaddleHigh,
    LeftPaddleLow,
    RightPaddleLow,
};

// Each of Inputs on SDL's pad: a button, or a trigger's axis.
struct Source {
    SDL_GamepadButton button;
    SDL_GamepadAxis axis;
};

constexpr std::array<Source, Inputs.size()> Sources{{
    {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_INVALID, SDL_GAMEPAD_AXIS_LEFT_TRIGGER},
    {SDL_GAMEPAD_BUTTON_INVALID, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, SDL_GAMEPAD_AXIS_INVALID},
    {SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, SDL_GAMEPAD_AXIS_INVALID},
}};

// The view, laid out as a pad: the triggers and shoulder buttons along the top, SHARE and OPTIONS
// beside the touch pad, the D-pad on its left and the face buttons on its right, the sticks below
// it with the back paddles on the sides, then the motion sensors' rows.
struct Button {
    Part input;
    Area area;
    // The D-pad's arrows, drawn in place of the buttons' names.
    std::string_view mark;
};

constexpr std::array<Button, 16> Buttons{{
    {L1, {0, 26, 120, 46}, {}},
    {R1, {420, 26, 540, 46}, {}},
    {Back, {150, 26, 226, 46}, {}},
    {Options, {314, 26, 390, 46}, {}},
    {PadUp, {44, 60, 76, 84}, "▲"},
    {PadLeft, {8, 94, 40, 118}, "◄"},
    {PadRight, {80, 94, 112, 118}, "►"},
    {PadDown, {44, 128, 76, 152}, "▼"},
    {Triangle, {430, 60, 506, 82}, {}},
    {Square, {396, 95, 466, 117}, {}},
    {Circle, {470, 95, 540, 117}, {}},
    {Cross, {430, 130, 506, 152}, {}},
    {LeftPaddleHigh, {0, 176, 76, 198}, {}},
    {LeftPaddleLow, {0, 206, 76, 228}, {}},
    {RightPaddleHigh, {464, 176, 540, 198}, {}},
    {RightPaddleLow, {464, 206, 540, 228}, {}},
}};
constexpr std::array<Area, 2> TriggerBars{Area{0, 0, 120, 20}, Area{420, 0, 540, 20}};
constexpr Area TouchPad{170, 52, 370, 140};
constexpr std::array<Area, 2> Sticks{Area{150, 166, 230, 246}, Area{310, 166, 390, 246}};
constexpr int MarkSize = 12;
// Each sensor's row: its name, then a bar for each axis.
constexpr int SensorNameRight = 106;
constexpr std::array<int, 2> SensorTops{262, 286};
constexpr int SensorHeight = 18;
constexpr std::array<std::array<int, 2>, 3> AxisBars{{{110, 248}, {256, 394}, {402, 540}}};
// The bars' ends: degrees per second, and g.
constexpr float TurnRange = 360.0f;
constexpr float PullRange = 2.0f;

// An input's colours: one the pad lacks, one let go and one held.
struct Shade {
    Color fill;
    Color edge;
    Color text;
};
constexpr Shade Missing{{255, 255, 255}, {215, 215, 215}, {175, 175, 175}};
constexpr Shade Released{{243, 243, 243}, {173, 173, 173}, {0, 0, 0}};
constexpr Shade Held{{0, 120, 215}, {0, 84, 153}, {255, 255, 255}};
// A bar's filled part, the marks of a stick and of the fingers, and a stick's or the touch
// pad's own text.
constexpr Color Travel{145, 200, 240};
constexpr Color Mark{0, 120, 215};
constexpr Color Faint{120, 120, 120};

constexpr u32 RumbleMs = 1000;
constexpr auto CloseHold = std::chrono::seconds{1};
constexpr int SampleRate = 48000;

const Shade& ShadeOf(bool has, bool down) {
    return !has ? Missing : down ? Held : Released;
}

float Axis(SDL_Gamepad* pad, SDL_GamepadAxis axis) {
    return std::clamp(static_cast<float>(SDL_GetGamepadAxis(pad, axis)) / 32767.0f, -1.0f, 1.0f);
}

// A value rounded to places decimals, never shown as -0.
float Rounded(float value, int places) {
    const float scale = std::pow(10.0f, static_cast<float>(places));
    return std::round(value * scale) / scale + 0.0f;
}

// A bar filled from its left edge to share, from 0 to 1, or, when centered, from its middle
// toward share, from -1 to 1.
void DrawBar(Canvas& canvas, const Area& area, bool has, float share, bool centered,
             const std::string& text) {
    const Shade& shade = has ? Released : Missing;
    canvas.Box(area, shade.fill, shade.edge);
    if (has) {
        const int inside = area.right - area.left - 2;
        const int start = area.left + 1 + (centered ? inside / 2 : 0);
        const float reach = std::clamp(share, centered ? -1.0f : 0.0f, 1.0f) *
                            static_cast<float>(centered ? inside / 2 : inside);
        const int end = start + static_cast<int>(std::lround(reach));
        if (end != start) {
            canvas.Box({std::min(start, end), area.top + 1, std::max(start, end), area.bottom - 1},
                       Travel, Travel);
        }
    }
    canvas.Text(area, text, shade.text, true);
}

// A stick's circle, held while it is pressed in, with its mark where it points.
void DrawStick(Canvas& canvas, const Area& area, bool has, bool down, float x, float y,
               const std::string& name) {
    const Shade& shade = ShadeOf(has, down);
    canvas.Ellipse(area, shade.fill, shade.edge);
    // The name above the circle and the position below it, where the mark covers neither.
    canvas.Text({area.left - 35, area.top - 20, area.right + 35, area.top - 4}, name,
                has ? Faint : Missing.text, true);
    if (!has) {
        return;
    }
    canvas.Text({area.left - 10, area.bottom + 1, area.right + 10, area.bottom + 15},
                fmt::format("{:+.2f}, {:+.2f}", Rounded(x, 2), Rounded(y, 2)), Released.text, true);
    // A stick pushed into a corner reaches past the circle: its mark stays on the edge.
    const float length = std::max(std::hypot(x, y), 1.0f);
    const int radius = (area.right - area.left - MarkSize) / 2 - 2;
    const int center_x =
        (area.left + area.right) / 2 + static_cast<int>(std::lround(x / length * radius));
    const int center_y =
        (area.top + area.bottom) / 2 + static_cast<int>(std::lround(y / length * radius));
    const Color mark = down ? shade.text : Mark;
    canvas.Ellipse({center_x - MarkSize / 2, center_y - MarkSize / 2, center_x + MarkSize / 2,
                    center_y + MarkSize / 2},
                   mark, mark);
}

// The test sound: two rising notes that fade, 0.768 s at 48 kHz, a whole number of the pad
// speaker streams' ticks (768 samples on a DualShock 4, 512 on a DualSense), so that none of it
// waits for more sound.
std::vector<float> TestSound() {
    constexpr size_t Length = 36864;
    constexpr std::array<float, 2> Notes{880.0f, 1320.0f};
    std::vector<float> sound(Length);
    for (size_t i = 0; i < Length; ++i) {
        const size_t note = i * Notes.size() / Length;
        const float t = static_cast<float>(i - note * Length / Notes.size()) / SampleRate;
        const float envelope = std::min(t / 0.005f, 1.0f) * std::exp(-10.0f * t);
        sound[i] = 0.4f * envelope * std::sin(2.0f * std::numbers::pi_v<float> * Notes[note] * t);
    }
    return sound;
}

// Plays sound on SDL's output device of that name, or on the default one when the name is the
// default's or no device has it, as the game opens its pad speaker port. named tells which.
std::unique_ptr<DeviceSound> PlayOnSdl(const std::string& device, const std::vector<float>& sound,
                                       bool& named, std::string& error) {
    SDL_AudioDeviceID id = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    named = false;
    int count = 0;
    if (SDL_AudioDeviceID* const ids =
            device != AudioDevices::Default ? SDL_GetAudioPlaybackDevices(&count) : nullptr) {
        for (int i = 0; i < count && !named; ++i) {
            const char* const name = SDL_GetAudioDeviceName(ids[i]);
            named = name != nullptr && device == name;
            id = named ? ids[i] : id;
        }
        SDL_free(ids);
    }
    const SDL_AudioSpec spec{SDL_AUDIO_F32, 1, SampleRate};
    auto played = std::make_unique<DeviceSound>();
    played->stream = SDL_OpenAudioDeviceStream(id, &spec, nullptr, nullptr);
    if (played->stream == nullptr ||
        !SDL_PutAudioStreamData(played->stream, sound.data(),
                                static_cast<int>(sound.size() * sizeof(float))) ||
        !SDL_FlushAudioStream(played->stream) || !SDL_ResumeAudioStreamDevice(played->stream)) {
        error = SDL_GetError();
        return nullptr;
    }
    return played;
}

// The same with OpenAL's device names.
std::unique_ptr<DeviceSound> PlayOnOpenAl(const std::string& device,
                                          const std::vector<float>& sound, bool& named,
                                          std::string& error) {
    auto played = std::make_unique<DeviceSound>();
    if (device != AudioDevices::Default) {
        played->device = alcOpenDevice(device.c_str());
    }
    named = played->device != nullptr;
    if (played->device == nullptr) {
        played->device = alcOpenDevice(nullptr);
    }
    if (played->device != nullptr) {
        played->context = alcCreateContext(played->device, nullptr);
    }
    if (played->context == nullptr || !alcMakeContextCurrent(played->context)) {
        error = alcGetString(played->device, alcGetError(played->device));
        return nullptr;
    }
    std::vector<ALshort> samples(sound.size());
    std::ranges::transform(sound, samples.begin(), [](float sample) {
        return static_cast<ALshort>(std::lround(std::clamp(sample, -1.0f, 1.0f) * 32767.0f));
    });
    alGenBuffers(1, &played->buffer);
    alBufferData(played->buffer, AL_FORMAT_MONO16, samples.data(),
                 static_cast<ALsizei>(samples.size() * sizeof(ALshort)), SampleRate);
    alGenSources(1, &played->source);
    alSourcei(played->source, AL_BUFFER, static_cast<ALint>(played->buffer));
    alSourcePlay(played->source);
    if (const ALenum fault = alGetError(); fault != AL_NO_ERROR) {
        error = alGetString(fault);
        return nullptr;
    }
    return played;
}

} // namespace

Session::Session() : gamepads{SDL_InitSubSystem(SDL_INIT_GAMEPAD)} {}

Session::~Session() {
    Close();
    sound.reset();
    if (audio) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
    if (gamepads) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }
}

std::vector<Pad> Session::Pads() const {
    std::vector<Pad> pads;
    int count = 0;
    SDL_JoystickID* const ids = gamepads ? SDL_GetGamepads(&count) : nullptr;
    if (ids == nullptr) {
        return pads;
    }
    for (int i = 0; i < count; ++i) {
        pads.push_back(
            {ids[i], Input::SelectedPad::NameOf(ids[i]), Input::SelectedPad::GuidOf(ids[i])});
    }
    SDL_free(ids);
    return pads;
}

void Session::Open(SDL_JoystickID id) {
    Close();
    pad = gamepads ? SDL_OpenGamepad(id) : nullptr;
    if (pad == nullptr) {
        return;
    }
    for (const SDL_SensorType sensor : {SDL_SENSOR_GYRO, SDL_SENSOR_ACCEL}) {
        if (SDL_GamepadHasSensor(pad, sensor)) {
            SDL_SetGamepadSensorEnabled(pad, sensor, true);
        }
    }
    Input::PadSpeaker::Attach(pad);
}

void Session::Close() {
    if (pad == nullptr) {
        return;
    }
    if (rumble_end) {
        Input::PadSpeaker::Rumble(pad, 0, 0, 0);
        rumble_end.reset();
    }
    Input::PadSpeaker::Detach(pad);
    SDL_CloseGamepad(pad);
    pad = nullptr;
    reading = {};
    held_since.reset();
}

bool Session::Connected() const {
    return pad != nullptr && SDL_GamepadConnected(pad);
}

bool Session::CanRumble() const {
    return Connected() && SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad),
                                                 SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
}

void Session::Update() {
    if (gamepads) {
        SDL_UpdateGamepads();
    }
    reading = {};
    if (!Connected()) {
        rumble_end.reset();
        held_since.reset();
        return;
    }
    for (size_t i = 0; i < Inputs.size(); ++i) {
        const Source& source = Sources[i];
        if (source.button != SDL_GAMEPAD_BUTTON_INVALID) {
            reading.has[i] = SDL_GamepadHasButton(pad, source.button);
            reading.down[i] = SDL_GetGamepadButton(pad, source.button);
        } else {
            reading.has[i] = SDL_GamepadHasAxis(pad, source.axis);
        }
    }
    reading.sticks = {Axis(pad, SDL_GAMEPAD_AXIS_LEFTX), Axis(pad, SDL_GAMEPAD_AXIS_LEFTY),
                      Axis(pad, SDL_GAMEPAD_AXIS_RIGHTX), Axis(pad, SDL_GAMEPAD_AXIS_RIGHTY)};
    reading.triggers = {Axis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER),
                        Axis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)};
    reading.touch_pad = SDL_GetNumGamepadTouchpads(pad) > 0;
    if (reading.touch_pad) {
        reading.touch_click = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_TOUCHPAD);
        const int fingers = SDL_GetNumGamepadTouchpadFingers(pad, 0);
        for (int finger = 0; finger < fingers; ++finger) {
            bool down = false;
            float x = 0.0f;
            float y = 0.0f;
            if (SDL_GetGamepadTouchpadFinger(pad, 0, finger, &down, &x, &y, nullptr) && down) {
                reading.fingers.push_back({x, y});
            }
        }
    }
    std::array<float, 3> data{};
    reading.gyro = SDL_GamepadSensorEnabled(pad, SDL_SENSOR_GYRO) &&
                   SDL_GetGamepadSensorData(pad, SDL_SENSOR_GYRO, data.data(), 3);
    if (reading.gyro) {
        std::ranges::transform(data, reading.turn.begin(), [](float radians) {
            return radians * 180.0f / std::numbers::pi_v<float>;
        });
    }
    reading.accelerometer = SDL_GamepadSensorEnabled(pad, SDL_SENSOR_ACCEL) &&
                            SDL_GetGamepadSensorData(pad, SDL_SENSOR_ACCEL, data.data(), 3);
    if (reading.accelerometer) {
        std::ranges::transform(data, reading.pull.begin(),
                               [](float accel) { return accel / SDL_STANDARD_GRAVITY; });
    }

    const Clock::time_point now = Clock::now();
    if (rumble_end && now >= *rumble_end) {
        Input::PadSpeaker::Rumble(pad, 0, 0, 0);
        rumble_end.reset();
    }
    if (!reading.down[Options] || !reading.down[Back]) {
        held_since.reset();
    } else if (!held_since) {
        held_since = now;
    }
}

void Session::Paint(Canvas& canvas, const Names& names) const {
    const Reading& r = reading;
    for (const Part trigger : {L2, R2}) {
        const float share = r.triggers[trigger - L2];
        DrawBar(canvas, TriggerBars[trigger - L2], r.has[trigger], share, false,
                r.has[trigger] ? fmt::format("{} {:.0f}%", names[trigger], share * 100.0f)
                               : names[trigger]);
    }
    for (const Button& button : Buttons) {
        const bool paddle = button.input >= LeftPaddleHigh;
        if (paddle && !r.has[button.input]) {
            continue;
        }
        const Shade& shade = ShadeOf(r.has[button.input], r.down[button.input]);
        canvas.Box(button.area, shade.fill, shade.edge);
        canvas.Text(button.area,
                    button.mark.empty() ? names[button.input] : std::string{button.mark},
                    shade.text, true);
    }

    const Shade& pad_shade = ShadeOf(r.touch_pad, r.touch_click);
    canvas.Box(TouchPad, pad_shade.fill, pad_shade.edge);
    canvas.Text(TouchPad, Language::Text("Touch Pad"),
                r.touch_pad && !r.touch_click ? Faint : pad_shade.text, true);
    const Color finger_mark = r.touch_click ? pad_shade.text : Mark;
    for (const auto& [x, y] : r.fingers) {
        const int center_x =
            TouchPad.left + 1 +
            static_cast<int>(std::lround(x * (TouchPad.right - TouchPad.left - 2)));
        const int center_y =
            TouchPad.top + 1 +
            static_cast<int>(std::lround(y * (TouchPad.bottom - TouchPad.top - 2)));
        canvas.Ellipse({center_x - MarkSize / 2, center_y - MarkSize / 2, center_x + MarkSize / 2,
                        center_y + MarkSize / 2},
                       finger_mark, finger_mark);
    }

    for (const Part stick : {L3, R3}) {
        const size_t side = stick - L3;
        DrawStick(canvas, Sticks[side], r.has[stick], r.down[stick], r.sticks[2 * side],
                  r.sticks[2 * side + 1], names[stick]);
    }

    static constexpr std::array<std::string_view, 3> Turns{"Pitch", "Yaw", "Roll"};
    static constexpr std::array<std::string_view, 3> Pulls{"X", "Y", "Z"};
    for (size_t row = 0; row < SensorTops.size(); ++row) {
        const bool gyro = row == 0;
        const bool has = gyro ? r.gyro : r.accelerometer;
        const int top = SensorTops[row];
        canvas.Text({0, top, SensorNameRight, top + SensorHeight},
                    Language::Text(gyro ? "Gyro" : "Accelerometer"),
                    has ? Released.text : Missing.text, false);
        for (size_t axis = 0; axis < AxisBars.size(); ++axis) {
            const Area bar{AxisBars[axis][0], top, AxisBars[axis][1], top + SensorHeight};
            const std::string name = gyro ? Language::Text(Turns[axis]) : std::string{Pulls[axis]};
            if (!has) {
                DrawBar(canvas, bar, false, 0.0f, true, name);
            } else if (gyro) {
                DrawBar(canvas, bar, true, r.turn[axis] / TurnRange, true,
                        fmt::format("{} {:+.0f}°/s", name, Rounded(r.turn[axis], 0)));
            } else {
                DrawBar(canvas, bar, true, r.pull[axis] / PullRange, true,
                        fmt::format("{} {:+.2f} g", name, Rounded(r.pull[axis], 2)));
            }
        }
    }
}

void Session::Rumble(bool large) {
    if (!Connected()) {
        return;
    }
    Input::PadSpeaker::Rumble(pad, large ? 0xFFFF : 0, large ? 0 : 0xFFFF, RumbleMs);
    rumble_end = Clock::now() + std::chrono::milliseconds{RumbleMs};
}

std::string Session::Play(u32 backend, const std::string& device) {
    sound.reset();
    // The game's names for no device and for the default one.
    if (device == "None") {
        return Language::Text("No sound plays: the DS4 Speaker Device is None.");
    }
    const bool default_device = device.empty() || device == AudioDevices::Default;
    const std::vector<float> test = TestSound();
    if (default_device && Connected() && Input::PadSpeaker::Play(pad, test)) {
        return Language::Text("Playing on the controller's speaker.");
    }
    const std::string name = default_device ? std::string{AudioDevices::Default} : device;
    bool named = false;
    std::string error;
    if (backend == AudioBackend::OpenAL) {
        sound = PlayOnOpenAl(name, test, named, error);
    } else {
        audio = audio || SDL_InitSubSystem(SDL_INIT_AUDIO);
        if (audio) {
            sound = PlayOnSdl(name, test, named, error);
        } else {
            error = SDL_GetError();
        }
    }
    if (!sound) {
        const std::array values{error};
        return Language::Text("The sound could not play: {0}", values);
    }
    if (named) {
        const std::array values{device};
        return Language::Text("Playing on {0}.", values);
    }
    return Language::Text("Playing on the default audio device, as the game does for this "
                          "controller.");
}

bool Session::HeldToClose() const {
    return held_since && Clock::now() - *held_since >= CloseHold;
}

std::string Session::NamesLayout(std::string_view prompts) const {
    std::string layout{prompts};
    if (layout == "auto") {
        layout = pad != nullptr ? PromptPacks::PadLayout(SDL_GetGamepadID(pad)) : "off";
    }
    // The keyboard's prompts leave the pad's buttons with the game's own names.
    return layout == "keyboard" ? "playstation" : layout;
}

} // namespace Gr2Port::Launcher::PadTest
