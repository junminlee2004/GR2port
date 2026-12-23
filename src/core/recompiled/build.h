// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Recompiled mode's libraries, built from the player's game by the generator the app carries
// (build-library.py), in the folder recompiled beside the executable. A start whose hook code no
// library holds saves it and starts again to build one; an Android app builds it in the same start.
namespace Core::Recompiled::Build {

/// A build: what comes before the generator's run, the run, and what comes after.
struct Job {
    /// What the progress window says the build is.
    std::string title;
    /// Before the run, off the window's thread. False stops the job.
    std::function<bool()> prepare;
    /// The generator's run: the program, its arguments and the variables added to the
    /// environment. It prints each step on a line of its own.
    std::filesystem::path program;
    std::vector<std::string> arguments;
    std::vector<std::pair<std::string, std::string>> environment;
    /// The file that receives the run's output.
    std::filesystem::path log;
    /// After the run succeeds: puts its libraries in place. False when that fails.
    std::function<bool()> install;
};

/// The folder beside the executable that holds the libraries.
std::filesystem::path Folder();

/// The build this start needs before the game runs, or nothing when the libraries are ready, the
/// setting recompiled_library names others or the app carries no generator. Runs after the game
/// check, which finds the game the build reads.
std::optional<Job> Needed();

/// The build of the library for the hook code saved at HookDump, for a start that builds it itself
/// (Android).
Job HookCode();

/// Where a start whose hook code no library holds saves it (a prefix for its two files), or nothing
/// when it cannot build or was started for the hook code already.
std::optional<std::filesystem::path> HookDump();

/// Starts the executable again to build the library of the hook code saved at HookDump. Returns
/// only when that fails.
void RestartForHookCode();

/// At the start: whether RestartForHookCode started this run. Such a run skips the launcher.
bool RestartedForHookCode();

} // namespace Core::Recompiled::Build
