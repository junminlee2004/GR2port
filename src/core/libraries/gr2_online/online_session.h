// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// What the emulator itself asks the Gravity Rush 2 server, outside the game's own requests: the
// launch gate, the avatar upload and the Dusty Token check.
namespace Libraries::Gr2Online::Session {

/// Subscribes to the sign-in of the user. The first sign-in asks the server whether this build
/// and this account may play (GET /clientgate). Called once, from RegisterLib.
void Arm();

/// Called for every request the game creates. The first one with online play on and the user signed
/// in uploads the avatar and checks the Dusty Tokens, on threads of their own.
void OnRequest();

} // namespace Libraries::Gr2Online::Session
