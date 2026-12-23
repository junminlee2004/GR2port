// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include "common/types.h"

// The launcher's updater: installs GR2port's latest stable release from GitHub.
namespace Gr2Port::Launcher::Updater {

/// A stable release whose build is ahead of this one.
struct Release {
    /// The release's title and its notes, as written on GitHub.
    std::string name;
    std::string notes;
    /// The address of the zip for this system.
    std::string zip;
};

/// A download as its window shows it.
struct Download {
    std::atomic<u64> received{};
    std::atomic<u64> size{};
    /// The window sets it to end the download.
    std::atomic<bool> stopped{};
};

/// Asks GitHub for the latest stable release on a thread of its own. Answers nothing when it is not
/// ahead of this build or GitHub does not answer.
std::future<std::optional<Release>> Check();

/// Downloads release's zip on a thread of its own and puts its files in place. The answer tells
/// whether they are, for the launcher to restart.
std::future<bool> Install(Release release, std::shared_ptr<Download> download);

} // namespace Gr2Port::Launcher::Updater
