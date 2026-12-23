// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <SDL3/SDL_joystick.h>

#include "common/types.h"
#include "core/file_sys/ifile.h"

union SDL_Event;

// Button prompt packs and mod packs for Gravity Rush 2, which replace members of the game's PSARC
// archives and maybe bytes of its executable. The game files stay as they are: an archive is read
// with a patched table of contents and the new members after its own bytes.
namespace PromptPacks {

/// Applies the code patches of the packs, or none of a pack whose code does not match. Runs once
/// the executable is loaded, before its code is decoded for the CPU patches.
void ApplyCodePatches();

/// Returns the handle the game reads an archive through: the original one, or one that serves
/// the archive with the members the active packs replace.
std::unique_ptr<Core::FileSys::IFile> WrapArchive(std::string_view guest_path,
                                                  std::unique_ptr<Core::FileSys::IFile> file);

/// Sets the size a path stat reports for an archive the active packs replace members of.
void FixArchiveStat(std::string_view guest_path, Core::FileSys::FileStat& stat);

/// The input config lines the button prompt pack applies on top of the player's own config, or an
/// empty path when no button prompt pack is active.
std::filesystem::path InputOverrideFile();

/// Whether motion sensors may be enabled while the button prompt pack is in use.
bool MotionAllowed();

/// The prompts of the launcher's Automatic setting: the layout of player 1's pad, "keyboard"
/// without a pad, "off" for the game's own PlayStation prompts.
std::string AutomaticLayout();

/// The button prompts GR2 shows on the launcher's Automatic setting while a connected pad plays:
/// "off" for the game's own PlayStation prompts.
std::string PadLayout(SDL_JoystickID id);

/// Before the game starts: writes the GR2 packs built into the executable to the user folder's
/// prompt_mods, each one whose manifest is missing there or different.
void InstallBundled();

/// Main thread, each event: on the Automatic setting the prompts follow the device of the last
/// input. The textures the game holds change at once, and the members it reads later too.
void OnInput(const SDL_Event& event);

/// The input config or the game's control type changed: draws the prompts of the player's bindings
/// again, on a thread of their own.
void OnBindings();

/// Texture init: keeps a texture built from a prompt, to change it later, and writes the current
/// prompt into its GNF blob if the blob holds another.
void OnTexture(VAddr texture, VAddr blob);

/// Texture destroy: the texture is no longer the game's.
void OnTextureDestroyed(VAddr texture);

} // namespace PromptPacks
