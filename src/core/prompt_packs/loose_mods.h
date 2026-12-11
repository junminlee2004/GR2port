// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "common/types.h"
#include "core/file_sys/ifile.h"

// Loose files of the game's -mods overlay that replace single members of its PSARC archives. The
// file <game>-mods/<folder>/<path> stands for the member <folder>/<path> of every archive that
// holds it; the archives' other members stay as they are. A file that no archive holds becomes a
// new member of one of them.
namespace PromptPacks::LooseMods {

struct File {
    std::string member; // Lower case, as the packs' member paths.
    std::string path;   // In the -mods overlay, as it names the file.
    u64 size{};
};

/// The files of the -mods overlay of /app0, listed at the first call.
const std::vector<File>& Files();

/// Opens one of the files for reading.
std::unique_ptr<Core::FileSys::IFile> Open(const File& file);

} // namespace PromptPacks::LooseMods
