// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace Core::Recompiled::Build {
struct Job;
}

// The window before the game: its splash with Play, Options and Quit, in the style of Rise of the
// Tomb Raider's launcher. -nolauncher skips it.
namespace Gr2Port::Launcher {

/// Sends standard output and error to the terminal that started the executable, which as a
/// Windows program has no console of its own. Redirected output stays as it is.
void AttachTerminal();

/// Shows text, the message that no game is found, with a link to choose the game's folder instead.
/// Returns the folder chosen, or nothing.
std::optional<std::filesystem::path> AskGameFolder(const std::string& text);

/// Shows the launcher until the player picks Play or Quit, and returns whether it was Play.
bool Run();

/// Builds recompiled mode's libraries behind a progress window, once what the build needs is there:
/// Apple's Command Line Tools on a Mac, the APK's generator on Android. Returns false when the
/// player stops it or it fails, which the window tells.
bool Recompile(const Core::Recompiled::Build::Job& job);

} // namespace Gr2Port::Launcher
