// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <memory>
#include <string>
#include <vector>

#include "common/singleton.h"
#include "common/string_util.h"
#include "core/file_sys/fs.h"
#include "core/prompt_packs/loose_mods.h"

namespace PromptPacks::LooseMods {

namespace {

using Core::FileSys::IBackend;
using Core::FileSys::MntPoints;

struct Mods {
    std::shared_ptr<IBackend> backend;
    std::vector<File> files;
};

void Walk(IBackend& backend, const std::string& dir, std::vector<File>& files) {
    const auto entries = backend.OpenDir(dir);
    Core::FileSys::DirEntry entry;
    while (entries && entries->Next(entry)) {
        const std::string path = dir.empty() ? entry.name : dir + '/' + entry.name;
        if (entry.is_directory) {
            Walk(backend, path, files);
        } else {
            files.push_back({Common::ToLower(path), path, entry.size});
        }
    }
}

// The -mods overlay as the mount of /app0 finds it: a folder or a .zar beside the game.
const Mods& GetMods() {
    static const Mods mods = [] {
        Mods found;
        auto* mounts = Common::Singleton<MntPoints>::Instance();
        if (const auto* app0 = mounts->GetMount("/app0")) {
            found.backend = mounts->CreateBackend(
                Core::FileSys::OverlayPath(app0->host_path, "-mods"), /*read_only=*/true);
        }
        if (found.backend) {
            Walk(*found.backend, "", found.files);
        }
        return found;
    }();
    return mods;
}

} // namespace

const std::vector<File>& Files() {
    return GetMods().files;
}

std::unique_ptr<Core::FileSys::IFile> Open(const File& file) {
    return GetMods().backend->Open(file.path, Common::FS::FileAccessMode::Read);
}

} // namespace PromptPacks::LooseMods
