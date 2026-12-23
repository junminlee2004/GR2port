// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <windows.h>

#include "common/types.h"

namespace Gr2Port::Launcher {

/// Shows the Test Controller Input dialog over owner on the pad with guid, else the first one.
/// prompts, the Button Prompts choice ("auto" for Automatic), names its buttons. The test sound
/// plays where the game's pad speaker port plays with backend and speaker_device.
void TestPad(HWND owner, const std::string& guid, std::string_view prompts, u32 backend,
             const std::string& speaker_device);

} // namespace Gr2Port::Launcher
