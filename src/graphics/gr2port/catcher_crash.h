// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>

// Gives the process a last word in the log when it dies: a fault, a terminate, an abort, a bad
// argument, a pure call, no memory or an exit. The word is what happened, where, and every
// thread's calls.
namespace Gr2Port::Catcher::Crash {

/// Once, early: installs the handlers; those there before still run after. The last words also go
/// to a file in log_folder, which the next run's log repeats.
void Install(const std::filesystem::path& log_folder);

/// Any thread, now and then: takes the abort signal back from code that took it after Install and
/// keeps theirs to run after. Each thread has its own terminate handler, so this also gives the
/// calling thread the catcher's.
void Keep();

} // namespace Gr2Port::Catcher::Crash
