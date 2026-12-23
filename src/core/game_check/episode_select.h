// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <string_view>

#include "core/file_sys/ifile.h"

// The game takes its command line from the dump's args.txt, which GR2port serves changed: with the
// region Free it shows the console language's text, which every dump holds, and the two Episode
// Select switches start it at its debug selects, Granular's before the other's.
namespace Gr2Port::EpisodeSelect {

/// The handle the game reads guest_path through: /app0/args.txt is served with the region Free
/// and, with a switch on, the launch script free_all_comp or story; any other file as file itself.
std::unique_ptr<Core::FileSys::IFile> WrapArgs(std::string_view guest_path,
                                               std::unique_ptr<Core::FileSys::IFile> file);

} // namespace Gr2Port::EpisodeSelect
