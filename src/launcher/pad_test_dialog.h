// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <windows.h>

#include "common/types.h"

namespace Gr2Port::Launcher {

/// Shows the Test Controller Input dialog over owner on the pad with guid, else the first one,
/// with its buttons named as the Button Prompts choice prompts shows them, "auto" for Automatic.
/// Its test sound plays where the game plays
/// the pad speaker port with the audio backend and the DS4 Speaker Device speaker_device.
void TestPad(HWND owner, const std::string& guid, std::string_view prompts, u32 backend,
             const std::string& speaker_device);

} // namespace Gr2Port::Launcher
