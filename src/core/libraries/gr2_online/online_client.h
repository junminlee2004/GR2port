// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <httplib.h>

namespace Libraries::Gr2Online {

/// The connection of this folder's requests: plain HTTP to the server of the game
/// (Host::GetServer), direct or, while the player has set one, through the proxy.
class ServerClient final : public httplib::ClientImpl {
public:
    ServerClient();

private:
    bool create_and_connect_socket(Socket& socket, httplib::Error& error) override;
};

} // namespace Libraries::Gr2Online
