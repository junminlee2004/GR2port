// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <vector>

#include "common/types.h"

struct SDL_Window;

namespace Gr2Port::Settings {
struct Display;
}

// The game's window, the only one: the emulator takes its input from it and the renderer draws in
// it. SDL creates and changes windows on the main thread only.
namespace Gr2Port::Window {

struct Size {
    u32 width;
    u32 height;
};

/// The HDR of the window's display. reported is true where the system tells it, on Windows and
/// Wayland. While on, white_nits and peak_nits are the display's SDR white and its peak.
struct Hdr {
    bool reported = false;
    bool on = false;
    float white_nits = 0.0f;
    float peak_nits = 0.0f;

    bool operator==(const Hdr&) const = default;
};

/// Main thread, at the emulator's start: creates the window, hidden. Returns null on failure.
SDL_Window* Open();

/// Any thread but the main one: has the main thread show the window as the settings choose it, on
/// Windows with the display's HDR on if they ask for it, and waits. Returns null without a window.
SDL_Window* Show();

/// The window's size in pixels as of its last resize. Any thread.
Size PixelSize();

/// The pixels of the desktop mode of the monitor the settings choose, 0 x 0 without one. Starts
/// SDL's video if needed. Any thread before Open, else the main thread.
Size DesktopSize(const Settings::Display& display);

/// The window's size the display settings ask for, in SDL's screen units: the monitor's desktop
/// mode with automatic_size, else width x height. As DesktopSize.
Size WantedSize(const Settings::Display& display);

/// The pixels of the desktop mode of the window's monitor, known once Show has run. Any thread.
Size MonitorDesktopSize();

/// The window's SDL id, or 0 before Open. Any thread.
u32 Id();

/// The HDR of the window's display, known once Show has run. Any thread.
Hdr DisplayHdr();

/// Main thread, as the emulator ends: turns the display's HDR off again where the game turned it
/// on.
void RestoreHdr();

/// The mode sizes of the window's monitor, smallest first, as the launcher lists them. Any thread.
std::vector<Size> MonitorSizes();

/// Any thread: has the window take the settings that changed since it last took them: fullscreen
/// and size, on the monitor it is on, and on Windows the display's HDR.
void Apply();

/// Main thread: switches the window between windowed and fullscreen as the settings choose it, on
/// the monitor it is on.
void ToggleFullscreen();

/// Main thread, when the window gains focus: enters fullscreen if the settings ask for it and the
/// window could not when it was shown, on macOS while the app was not yet active.
void OnFocusGained();

/// Any thread: if free is true, shows the cursor and lets it move over the window, where a
/// prompt's buttons take the mouse; otherwise hides and holds it again for the camera.
void FreeCursor(bool free);

} // namespace Gr2Port::Window
