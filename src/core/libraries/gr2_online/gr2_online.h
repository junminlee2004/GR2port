// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

namespace Core::Loader {
class SymbolsResolver;
}

namespace Libraries::Gr2Online {

/// Online play of Gravity Rush 2 against its own server. Registers nothing for any other title.
void RegisterLib(Core::Loader::SymbolsResolver* sym);

// The libraries RegisterLib registers, each in the file named after it.
namespace Http {
/// libSceHttp as Gravity Rush 2 uses it: every request goes to the server of the game, as plain
/// HTTP, with the headers that identify the player.
void RegisterLib(Core::Loader::SymbolsResolver* sym);
} // namespace Http

namespace NpAuth {
/// The libSceNpAuth functions that hand out an authorization code. They answer as the emulator's
/// library does, with a longer code: the game's toolkit builds no login request with the
/// emulator's short one.
void RegisterLib(Core::Loader::SymbolsResolver* sym);
} // namespace NpAuth

namespace NpManager {
/// The libSceNpManager functions Gravity Rush 2 needs in another form: the player's name, the
/// sign-in state for the game's toolkit, and the avatar address.
void RegisterLib(Core::Loader::SymbolsResolver* sym);
} // namespace NpManager

namespace NpWebApi {
/// libSceNpWebApi for the profile and friend list lookups of the game: they are answered by the
/// server of the game, not by PSN.
void RegisterLib(Core::Loader::SymbolsResolver* sym);
} // namespace NpWebApi

namespace Secure {
/// The two libSceSecure functions that would encrypt a request and decrypt a reply. The server
/// reads and writes plain text, so both leave the buffer alone.
void RegisterLib(Core::Loader::SymbolsResolver* sym);
} // namespace Secure

namespace Stat {
/// lstat, fstatat and _fstat, which the emulator leaves unresolved.
void RegisterLib(Core::Loader::SymbolsResolver* sym);
} // namespace Stat

} // namespace Libraries::Gr2Online
