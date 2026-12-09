// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>
#ifdef _WIN32
#include <windows.h>
#endif

#include "common/logging/log.h"
#include "input/controller.h"
#include "input/input_mouse.h"

#include "graphics/gr2port/capture.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/vblank.h"
#include "graphics/gr2port/window.h"

namespace Gr2Port::Window {

namespace {

SDL_Window* g_window = nullptr;
std::atomic<SDL_WindowID> g_window_id{0};
// The pixel size, width in the high 32 bits.
std::atomic<u64> g_size{0};
std::mutex g_sizes_mutex;
// Under g_sizes_mutex.
std::vector<Size> g_monitor_sizes;
Size g_desktop_size{};
// Main thread: the settings' display as the window last took it.
Settings::Display g_shown;
std::mutex g_hdr_mutex;
// Under g_hdr_mutex.
Hdr g_hdr;

void StoreSize(int width, int height) {
    g_size.store(static_cast<u64>(width) << 32 | static_cast<u32>(height),
                 std::memory_order_relaxed);
}

// Whether the print screen key is down. Windows tells SDL of that key only when it is released,
// so there the key's own state is read.
bool PrintScreenHeld() {
#ifdef _WIN32
    return (GetAsyncKeyState(VK_SNAPSHOT) & 0x8000) != 0;
#else
    return SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_PRINTSCREEN];
#endif
}

// Tells the vblank the refresh rate of the monitor the window is on.
void StoreRefreshRate() {
    const SDL_DisplayMode* const mode =
        SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_window));
    double rate = 0.0;
    if (mode != nullptr) {
        rate =
            mode->refresh_rate_denominator > 0
                ? static_cast<double>(mode->refresh_rate_numerator) / mode->refresh_rate_denominator
                : mode->refresh_rate;
    }
    Vblank::SetRefreshRate(rate);
}

// A display mode's size in pixels: its size in screen units times its pixel density.
Size PixelsOf(const SDL_DisplayMode& mode) {
    return {static_cast<u32>(std::lround(static_cast<float>(mode.w) * mode.pixel_density)),
            static_cast<u32>(std::lround(static_cast<float>(mode.h) * mode.pixel_density))};
}

// Keeps the sizes of the monitor's modes of at least 800 x 600 and of its current mode, as the
// launcher lists them.
void StoreMonitorSizes() {
    const SDL_DisplayID monitor = SDL_GetDisplayForWindow(g_window);
    std::set<std::pair<u32, u32>> found;
    const auto add = [&found](const SDL_DisplayMode& mode) {
        if (mode.w >= 800 && mode.h >= 600 && std::lround(mode.refresh_rate) > 1) {
            found.emplace(static_cast<u32>(mode.w), static_cast<u32>(mode.h));
        }
    };
    int count = 0;
    if (SDL_DisplayMode** const modes = SDL_GetFullscreenDisplayModes(monitor, &count)) {
        for (int i = 0; i < count; ++i) {
            add(*modes[i]);
        }
        SDL_free(modes);
    }
    if (const SDL_DisplayMode* const current = SDL_GetCurrentDisplayMode(monitor)) {
        add(*current);
    }
    std::vector<Size> sizes;
    for (const auto& [width, height] : found) {
        sizes.push_back({width, height});
    }
    const SDL_DisplayMode* const desktop = SDL_GetDesktopDisplayMode(monitor);
    std::scoped_lock lock{g_sizes_mutex};
    g_monitor_sizes = std::move(sizes);
    g_desktop_size = desktop != nullptr ? PixelsOf(*desktop) : Size{};
}

// Keeps the HDR of the window's display as SDL tells it.
void StoreHdr() {
    Hdr hdr;
#ifdef _WIN32
    hdr.reported = true;
#else
    const char* const driver = SDL_GetCurrentVideoDriver();
    hdr.reported = driver != nullptr && std::strcmp(driver, "wayland") == 0;
#endif
    const SDL_PropertiesID props = SDL_GetWindowProperties(g_window);
    hdr.on =
        hdr.reported && SDL_GetBooleanProperty(props, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false);
    if (hdr.on) {
#ifdef _WIN32
        // Windows tells the SDR white in units of scRGB's 1, 80 nits.
        hdr.white_nits =
            SDL_GetFloatProperty(props, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 1.0f) * 80.0f;
#else
        // A Wayland compositor shows ST 2084's reference white, BT.2408's 203 nits, at its own SDR
        // white.
        hdr.white_nits = 203.0f;
#endif
        hdr.peak_nits =
            SDL_GetFloatProperty(props, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f) * hdr.white_nits;
    }
    std::scoped_lock lock{g_hdr_mutex};
    if (hdr == g_hdr) {
        return;
    }
    g_hdr = hdr;
    if (hdr.on) {
        LOG_INFO(Render_Vulkan,
                 "GR2port: the window's display shows HDR, its SDR white at {:.0f} nits and its "
                 "peak at {:.0f}",
                 hdr.white_nits, hdr.peak_nits);
    } else if (hdr.reported) {
        LOG_INFO(Render_Vulkan, "GR2port: the window's display shows SDR");
    }
}

#ifdef _WIN32
// Windows 11 24H2 keeps HDR apart from advanced colour, which there may be wide colour alone. Its
// requests, which the SDK names only for builds that target that Windows: the display's colour,
// whose flags tell in bit 4 whether it supports HDR and whose mode is 2 while it shows HDR, and its
// HDR switch.
constexpr auto GetColorInfo2 = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(15);
constexpr auto SetHdrState = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(16);
constexpr UINT32 HdrSupported = 1u << 4;
constexpr UINT32 HdrMode = 2;
struct ColorInfo2 {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    UINT32 flags;
    DISPLAYCONFIG_COLOR_ENCODING encoding;
    UINT32 bits_per_channel;
    UINT32 mode;
};
struct HdrState {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    UINT32 enable;
};

// A display path's target, and whether Windows takes the 24H2 requests for it.
struct Target {
    LUID adapter;
    UINT32 id;
    bool hdr_state;
};

struct HdrSwitch {
    bool supported;
    bool on;
};

// The target of the active display path that shows the window's monitor.
std::optional<Target> WindowTarget() {
    const auto window = static_cast<HWND>(SDL_GetPointerProperty(
        SDL_GetWindowProperties(g_window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    if (window == nullptr ||
        !GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) {
        return std::nullopt;
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
    LONG result = ERROR_INSUFFICIENT_BUFFER;
    while (result == ERROR_INSUFFICIENT_BUFFER) {
        UINT32 path_count = 0;
        UINT32 mode_count = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) !=
            ERROR_SUCCESS) {
            return std::nullopt;
        }
        paths.resize(path_count);
        modes.resize(mode_count);
        result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count,
                                    modes.data(), nullptr);
        paths.resize(path_count);
    }
    if (result != ERROR_SUCCESS) {
        return std::nullopt;
    }
    for (const DISPLAYCONFIG_PATH_INFO& path : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source),
                         path.sourceInfo.adapterId, path.sourceInfo.id};
        if (DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS &&
            std::wcscmp(source.viewGdiDeviceName, monitor.szDevice) == 0) {
            return Target{path.targetInfo.adapterId, path.targetInfo.id, false};
        }
    }
    return std::nullopt;
}

// The target's HDR as Windows tells it, which also tells whether it takes the 24H2 requests.
std::optional<HdrSwitch> ReadHdr(Target& target) {
    ColorInfo2 color{};
    color.header = {GetColorInfo2, sizeof(color), target.adapter, target.id};
    if (DisplayConfigGetDeviceInfo(&color.header) == ERROR_SUCCESS) {
        target.hdr_state = true;
        return HdrSwitch{(color.flags & HdrSupported) != 0, color.mode == HdrMode};
    }
    DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO advanced{};
    advanced.header = {DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO, sizeof(advanced),
                       target.adapter, target.id};
    if (DisplayConfigGetDeviceInfo(&advanced.header) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    target.hdr_state = false;
    return HdrSwitch{advanced.advancedColorSupported != 0, advanced.advancedColorEnabled != 0};
}

bool SwitchHdr(const Target& target, bool on) {
    if (target.hdr_state) {
        HdrState state{};
        state.header = {SetHdrState, sizeof(state), target.adapter, target.id};
        state.enable = on ? 1 : 0;
        return DisplayConfigSetDeviceInfo(&state.header) == ERROR_SUCCESS;
    }
    DISPLAYCONFIG_SET_ADVANCED_COLOR_STATE state{};
    state.header = {DISPLAYCONFIG_DEVICE_INFO_SET_ADVANCED_COLOR_STATE, sizeof(state),
                    target.adapter, target.id};
    state.enableAdvancedColor = on ? 1 : 0;
    return DisplayConfigSetDeviceInfo(&state.header) == ERROR_SUCCESS;
}

// Main thread: the target whose HDR the game turned on.
std::optional<Target> g_turned_on;

// Turns the HDR of the window's display on where the display supports HDR and shows none.
void TurnHdrOn() {
    if (g_turned_on) {
        return;
    }
    std::optional<Target> target = WindowTarget();
    const std::optional<HdrSwitch> state = target ? ReadHdr(*target) : std::nullopt;
    if (!state) {
        LOG_WARNING(Render_Vulkan, "GR2port: Windows tells nothing of the window's display's HDR");
        return;
    }
    if (!state->supported) {
        LOG_INFO(Render_Vulkan, "GR2port: the window's display has no HDR, so the game shows SDR");
        return;
    }
    if (state->on) {
        return;
    }
    if (!SwitchHdr(*target, true)) {
        LOG_WARNING(Render_Vulkan,
                    "GR2port: Windows did not turn the display's HDR on, so the game shows SDR");
        return;
    }
    g_turned_on = target;
    LOG_INFO(Render_Vulkan, "GR2port: turned the window's display's HDR on");
}
#endif

bool SDLCALL WatchEvents(void*, SDL_Event* event) {
    if (event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED &&
        event->window.windowID == g_window_id.load(std::memory_order_relaxed)) {
        StoreSize(event->window.data1, event->window.data2);
    }
    // The window is on another monitor, or a monitor runs another mode.
    if (event->type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED ||
        (event->type == SDL_EVENT_WINDOW_DISPLAY_CHANGED &&
         event->window.windowID == g_window_id.load(std::memory_order_relaxed))) {
        StoreRefreshRate();
        StoreMonitorSizes();
    }
    if ((event->type == SDL_EVENT_WINDOW_HDR_STATE_CHANGED ||
         event->type == SDL_EVENT_WINDOW_DISPLAY_CHANGED) &&
        event->window.windowID == g_window_id.load(std::memory_order_relaxed)) {
        StoreHdr();
    }
    // Shift + Print Screen + F2 stops the capture, and starts it again. The picture stands still
    // while it is stopped, so no key alone does it.
    if (event->type == SDL_EVENT_KEY_DOWN && event->key.key == SDLK_F2 && !event->key.repeat &&
        (event->key.mod & SDL_KMOD_SHIFT) != 0 && PrintScreenHeld()) {
        Capture::ToggleCapture();
    }
    return true;
}

SDL_DisplayID ChosenDisplay(const Settings::Display& display);

// The desktop mode of the monitor the display settings choose, starting SDL's video if it has not
// started.
std::optional<SDL_DisplayMode> DesktopMode(const Settings::Display& display) {
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        return std::nullopt;
    }
    const SDL_DisplayMode* const found = SDL_GetDesktopDisplayMode(ChosenDisplay(display));
    std::optional<SDL_DisplayMode> mode;
    if (found != nullptr) {
        mode = *found;
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return mode;
}

SDL_DisplayID ChosenDisplay(const Settings::Display& display) {
    if (display.monitor) {
        const SDL_Point point{display.monitor->x, display.monitor->y};
        if (const SDL_DisplayID id = SDL_GetDisplayForPoint(&point); id != 0) {
            return id;
        }
    }
    return SDL_GetPrimaryDisplay();
}

// Exclusive fullscreen switches the monitor to the closest mode; otherwise the window covers the
// monitor at its desktop mode.
void EnterFullscreen(SDL_DisplayID screen, const Settings::Display& display) {
    SDL_DisplayMode mode{};
    const SDL_DisplayMode* wanted = nullptr;
    // Automatic takes the mode of the desktop's size in pixels: the monitor's own mode under a
    // scaled desktop.
    const Size size =
        display.automatic_size ? DesktopSize(display) : Size{display.width, display.height};
    if (display.exclusive &&
        SDL_GetClosestFullscreenDisplayMode(
            screen, static_cast<int>(size.width), static_cast<int>(size.height),
            static_cast<float>(display.refresh_rate), false, &mode)) {
        wanted = &mode;
    }
    if (!SDL_SetWindowFullscreenMode(g_window, wanted) ||
        !SDL_SetWindowFullscreen(g_window, true)) {
        LOG_ERROR(Render_Vulkan, "GR2port: no fullscreen: {}", SDL_GetError());
    }
}

// Main thread: the settings ask for fullscreen, and the window has not had focus since it was
// shown, so the fullscreen request waits for it.
bool g_fullscreen_on_focus = false;

void SDLCALL ShowOnMainThread(void*) {
    const Settings::Display display = Settings::Get().display;
#ifdef _WIN32
    if (display.hdr) {
        TurnHdrOn();
    }
#endif
    SDL_ShowWindow(g_window);
    if (display.fullscreen) {
#ifdef __APPLE__
        // macOS takes a fullscreen request only from the active app and drops any other without an
        // error. Started without the launcher, nothing has made the app active yet: the raise asks
        // macOS for that, which it may refuse, and the request waits until the window has focus.
        SDL_RaiseWindow(g_window);
        g_fullscreen_on_focus = (SDL_GetWindowFlags(g_window) & SDL_WINDOW_INPUT_FOCUS) == 0;
        if (!g_fullscreen_on_focus) {
            EnterFullscreen(ChosenDisplay(display), display);
        }
#else
        EnterFullscreen(ChosenDisplay(display), display);
#endif
    }
    // The mouse turns the camera: while the window has focus, the cursor is hidden and held. Touch
    // pad swipes need a free cursor instead.
    if (!Input::IsTouchpadSwipeEnabled() && !SDL_SetWindowRelativeMouseMode(g_window, true)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the window cannot hold the mouse: {}", SDL_GetError());
    }
    SDL_SyncWindow(g_window);
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(g_window, &width, &height);
    StoreSize(width, height);
    StoreRefreshRate();
    StoreMonitorSizes();
    StoreHdr();
    g_shown = display;
}

void SDLCALL ApplyOnMainThread(void*) {
    const Settings::Display display = Settings::Get().display;
#ifdef _WIN32
    if (display.hdr != g_shown.hdr) {
        g_shown.hdr = display.hdr;
        if (display.hdr) {
            TurnHdrOn();
        } else {
            RestoreHdr();
        }
    }
#endif
    if (display.fullscreen == g_shown.fullscreen && display.exclusive == g_shown.exclusive &&
        display.automatic_size == g_shown.automatic_size && display.width == g_shown.width &&
        display.height == g_shown.height) {
        return;
    }
    g_shown = display;
    if (display.fullscreen) {
        EnterFullscreen(SDL_GetDisplayForWindow(g_window), display);
        return;
    }
    if ((SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) != 0 &&
        !SDL_SetWindowFullscreen(g_window, false)) {
        LOG_ERROR(Render_Vulkan, "GR2port: no windowed mode: {}", SDL_GetError());
    }
    const Size size = WantedSize(display);
    SDL_SetWindowSize(g_window, static_cast<int>(size.width), static_cast<int>(size.height));
}

// Main thread: the mouse's mode before a prompt freed the cursor, while the cursor is free.
Input::MouseMode g_freed_mode = Input::MouseMode::Off;

// While the cursor is free, the mouse turns neither the camera nor the stick.
void SDLCALL FreeCursorOnMainThread(void*) {
    g_freed_mode = Input::GetMouseMode();
    Input::SetMouseMode(Input::MouseMode::Off);
    SDL_SetWindowRelativeMouseMode(g_window, false);
}

void SDLCALL HoldCursorOnMainThread(void*) {
    Input::SetMouseMode(g_freed_mode);
    SDL_SetWindowRelativeMouseMode(g_window, !Input::IsTouchpadSwipeEnabled());
}

} // namespace

Size DesktopSize(const Settings::Display& display) {
    const std::optional<SDL_DisplayMode> mode = DesktopMode(display);
    return mode ? PixelsOf(*mode) : Size{};
}

Size WantedSize(const Settings::Display& display) {
    if (display.automatic_size) {
        if (const std::optional<SDL_DisplayMode> mode = DesktopMode(display)) {
            return {static_cast<u32>(mode->w), static_cast<u32>(mode->h)};
        }
    }
    return {display.width, display.height};
}

Size MonitorDesktopSize() {
    std::scoped_lock lock{g_sizes_mutex};
    return g_desktop_size;
}

SDL_Window* Open() {
    const Settings::Display display = Settings::Get().display;
    const SDL_DisplayID screen = ChosenDisplay(display);
    const Size initial = WantedSize(display);
    const int initial_width = static_cast<int>(initial.width);
    const int initial_height = static_cast<int>(initial.height);
    const SDL_PropertiesID props = SDL_CreateProperties();
    // "Gravity Rush 2(TM)" in UTF-8.
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "Gravity Rush 2\xE2\x84\xA2");
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER,
                          SDL_WINDOWPOS_CENTERED_DISPLAY(screen));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER,
                          SDL_WINDOWPOS_CENTERED_DISPLAY(screen));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, initial_width);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, initial_height);
#ifdef __ANDROID__
    // The renderer makes the surface through a Vulkan loader of its own (device.cpp), and the game
    // fills the screen.
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, true);
#else
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, true);
#endif
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    // The swapchain takes the screen's own pixels on a scaled desktop. The window's size stays in
    // the desktop's units.
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
    // The renderer shows it with its first picture.
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, true);
    g_window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (g_window == nullptr) {
        LOG_ERROR(Render_Vulkan, "GR2port: no window: {}", SDL_GetError());
        return nullptr;
    }
    int width = initial_width;
    int height = initial_height;
    SDL_GetWindowSizeInPixels(g_window, &width, &height);
    StoreSize(width, height);
    g_window_id.store(SDL_GetWindowID(g_window), std::memory_order_relaxed);
    SDL_AddEventWatch(&WatchEvents, nullptr);
    return g_window;
}

SDL_Window* Show() {
    if (g_window == nullptr) {
        return nullptr;
    }
    if (!SDL_RunOnMainThread(&ShowOnMainThread, nullptr, true)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the main thread did not show the window: {}",
                  SDL_GetError());
        return nullptr;
    }
    return g_window;
}

Size PixelSize() {
    const u64 size = g_size.load(std::memory_order_relaxed);
    return {static_cast<u32>(size >> 32), static_cast<u32>(size)};
}

u32 Id() {
    return g_window_id.load(std::memory_order_relaxed);
}

Hdr DisplayHdr() {
    std::scoped_lock lock{g_hdr_mutex};
    return g_hdr;
}

void RestoreHdr() {
#ifdef _WIN32
    if (!g_turned_on) {
        return;
    }
    Target target = *g_turned_on;
    g_turned_on.reset();
    const std::optional<HdrSwitch> state = ReadHdr(target);
    if (!state || !state->on) {
        return;
    }
    if (SwitchHdr(target, false)) {
        LOG_INFO(Render_Vulkan, "GR2port: turned the window's display's HDR off again");
    } else {
        LOG_WARNING(Render_Vulkan, "GR2port: Windows did not turn the display's HDR off again");
    }
#endif
}

std::vector<Size> MonitorSizes() {
    std::scoped_lock lock{g_sizes_mutex};
    return g_monitor_sizes;
}

void Apply() {
    if (g_window != nullptr && !SDL_RunOnMainThread(&ApplyOnMainThread, nullptr, false)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the main thread did not take the display settings: {}",
                  SDL_GetError());
    }
}

void OnFocusGained() {
    if (!g_fullscreen_on_focus) {
        return;
    }
    g_fullscreen_on_focus = false;
    const Settings::Display display = Settings::Get().display;
    if (display.fullscreen) {
        EnterFullscreen(SDL_GetDisplayForWindow(g_window), display);
    }
}

void ToggleFullscreen() {
    if (g_window == nullptr) {
        return;
    }
    if ((SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) != 0) {
        if (!SDL_SetWindowFullscreen(g_window, false)) {
            LOG_ERROR(Render_Vulkan, "GR2port: no windowed mode: {}", SDL_GetError());
        }
    } else {
        EnterFullscreen(SDL_GetDisplayForWindow(g_window), Settings::Get().display);
    }
}

void FreeCursor(bool free) {
    if (!SDL_RunOnMainThread(free ? &FreeCursorOnMainThread : &HoldCursorOnMainThread, nullptr,
                             false)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the main thread did not take the cursor: {}",
                  SDL_GetError());
    }
}

} // namespace Gr2Port::Window
