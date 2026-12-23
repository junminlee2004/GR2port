// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <windows.h>

namespace Gr2Port::Launcher {

/// Over owner: tells a player with an NVIDIA RTX GPU to update a driver too old for DLSS, until
/// Don't show again is ticked.
void ShowNvidiaDriverNotice(HWND owner);

/// Over owner: tells a player with an Intel Iris Xe GPU to go to driver 32.0.101.6881, since newer
/// ones can show the game a black screen, until Don't show again is picked.
void ShowIntelDriverNotice(HWND owner);

} // namespace Gr2Port::Launcher
