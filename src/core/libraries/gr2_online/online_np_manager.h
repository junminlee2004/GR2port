// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

namespace Core::Loader {
class SymbolsResolver;
}

namespace Libraries::Gr2Online::NpManager {

/// The libSceNpManager functions Gravity Rush 2 needs in another form: the player's name, the
/// sign-in state for the game's toolkit, and the avatar address.
void RegisterLib(Core::Loader::SymbolsResolver* sym);

} // namespace Libraries::Gr2Online::NpManager
