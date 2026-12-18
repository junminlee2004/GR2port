// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <string>
#include "common/types.h"

#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

// The player's SOCKS5 proxy for online play, which the launcher's Online tab sets. While one is
// set, the shadNet session and every request to the game's server connect through it. Nothing
// else of the emulator does.
namespace Libraries::Gr2Online::Proxy {

#ifdef _WIN32
using Socket = SOCKET;
inline constexpr Socket NoSocket = INVALID_SOCKET;
#else
using Socket = int;
inline constexpr Socket NoSocket = -1;
#endif

/// A proxy is set. Read from the settings on each call.
bool On();

/// Connects to host:port through the proxy, which looks a host's name up itself, within timeout
/// for the whole way. The caller has started Winsock. Returns a blocking socket without
/// time-outs, or NoSocket with the reason in the log.
Socket Connect(const std::string& host, u16 port, std::chrono::milliseconds timeout);

} // namespace Libraries::Gr2Online::Proxy
