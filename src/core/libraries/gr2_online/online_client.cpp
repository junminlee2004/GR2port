// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <chrono>
#include "core/libraries/gr2_online/online_client.h"
#include "core/libraries/gr2_online/online_host.h"
#include "core/libraries/gr2_online/online_proxy.h"

namespace Libraries::Gr2Online {

ServerClient::ServerClient()
    : httplib::ClientImpl{Host::GetServer().host, Host::GetServer().port} {}

bool ServerClient::create_and_connect_socket(Socket& socket, httplib::Error& error) {
    if (!Proxy::On()) {
        return httplib::ClientImpl::create_and_connect_socket(socket, error);
    }
    // The connection's time-out covers the way through the proxy.
    const auto timeout = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::seconds{connection_timeout_sec_} +
        std::chrono::microseconds{connection_timeout_usec_});
    socket.sock = Proxy::Connect(host_, static_cast<u16>(port_), timeout);
    if (socket.sock == Proxy::NoSocket) {
        error = httplib::Error::ProxyConnection;
        return false;
    }
    return true;
}

} // namespace Libraries::Gr2Online
