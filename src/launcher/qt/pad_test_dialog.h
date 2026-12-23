// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <string_view>

#include "common/types.h"

class QWidget;

namespace Gr2Port::Launcher {

/// Shows the Test Controller Input dialog over owner, on the pad with guid or else the first one.
/// prompts is the Button Prompts choice that names the buttons, "auto" for Automatic. The test
/// sound plays with the audio backend on speaker_device, where the game plays the pad speaker port.
void TestPad(QWidget* owner, const std::string& guid, std::string_view prompts, u32 backend,
             const std::string& speaker_device);

} // namespace Gr2Port::Launcher
