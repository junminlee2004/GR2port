// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "common/types.h"

// What the online play of Gravity Rush 2 takes from the emulator: the running title, the local
// user, NpHandler's shadNet session, the settings and the on-screen notices.
namespace Libraries::Gr2Online::Host {

/// Version of the online protocol, sent as X-GR2-Version. The server turns away a client whose
/// version is below its minimum.
constexpr int OnlineVersion = 1;

/// The running title is Gravity Rush 2.
bool IsGravityRush2();

/// Serial of the running title. Its saves are in userdata/savedata/Serial().
std::string_view Serial();

/// The user the game plays as, player 1. -1 when there is none.
s32 UserId();

/// Online play is on: the "connected to network" setting is set and a server is configured. Read
/// on each call. While it is false no request leaves this folder.
bool Connected();

/// The user has a shadNet session right now. This is what the game is told.
bool SignedIn();

/// The user signed in to shadNet during this run. PlayerName and BearerToken keep that sign-in
/// while the session is down, because the game's server checks the token itself.
bool HasIdentity();

/// The Online ID of the user's shadNet sign-in, or the local user's name without one. Control bytes
/// are removed, so it can go into a header. Empty when there is no user.
std::string PlayerName();

/// The bearer token of the user's latest shadNet sign-in, which the server checks. Empty without a
/// sign-in. Waits up to 2.5 s, once per sign-in, for a token still on its way.
std::string BearerToken();

/// X-GR2-Player, X-GR2-Auth and X-GR2-Version as the server reads them. A header with no value
/// is left out.
std::vector<std::pair<std::string, std::string>> IdentityHeaders();

struct Server {
    std::string host;
    int port;
};

/// Where the game's requests go: GR2port's server.
const Server& GetServer();

/// Calls cb after every sign-in and sign-out of a user, on the thread that changed the state.
/// May be called before the session exists.
void OnSignInChange(std::function<void(s32 user_id, bool signed_in)> cb);

/// Shows a notice in the shadNet notification layer.
void Notify(std::string text);

} // namespace Libraries::Gr2Online::Host
