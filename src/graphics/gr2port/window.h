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

/// The HDR of the window's display. Where the system tells it, on Windows and Wayland, reported is
/// true, on tells whether the display shows HDR, and while it does white_nits and peak_nits are its
/// SDR white and its peak.
struct Hdr {
    bool reported = false;
    bool on = false;
    float white_nits = 0.0f;
    float peak_nits = 0.0f;

    bool operator==(const Hdr&) const = default;
};

/// Main thread, at the emulator's start: creates the window, hidden. Returns null on failure.
SDL_Window* Open();

/// Any thread but the main one: shows the window as the settings choose it, with the HDR setting
/// on Windows turning the display's HDR on first, waits until the main thread has done so, and
/// returns it. Returns null without a window.
SDL_Window* Show();

/// The window's size in pixels as of its last resize. Any thread.
Size PixelSize();

/// The size in pixels of the desktop mode of the monitor the display settings choose, starting
/// SDL's video if it has not started; 0 x 0 when there is none. Any thread before Open, else the
/// main thread.
Size DesktopSize(const Settings::Display& display);

/// The window's size the display settings ask for, in SDL's screen units: the monitor's desktop
/// mode with automatic_size, else width x height. As DesktopSize.
Size WantedSize(const Settings::Display& display);

/// The size in pixels of the desktop mode of the window's monitor, as of the window's show or its
/// last change of monitor or mode. Any thread.
Size MonitorDesktopSize();

/// The window's SDL id, or 0 before Open. Any thread.
u32 Id();

/// The HDR of the window's display as of the window's show or its last change of display or of
/// HDR. Any thread.
Hdr DisplayHdr();

/// Main thread, as the emulator ends: turns the display's HDR off again where the game turned it
/// on.
void RestoreHdr();

/// The sizes of the display modes of the window's monitor, from the smallest, as the launcher
/// lists them, as of the window's show or its last change of monitor or mode. Any thread.
std::vector<Size> MonitorSizes();

/// Any thread: shows the window as the settings choose it now, on the monitor it is on, when
/// their fullscreen or size differ from the ones it last took, and on Windows turns the display's
/// HDR on or back off when the HDR setting changed.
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
