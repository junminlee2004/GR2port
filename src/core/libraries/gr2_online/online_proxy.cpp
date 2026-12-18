// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <cstring>
#include <string_view>
#include <vector>
#include "common/logging/log.h"
#include "core/libraries/gr2_online/online_proxy.h"
#include "graphics/gr2port/settings.h"

#ifdef _WIN32
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace Libraries::Gr2Online::Proxy {

namespace {

using Clock = std::chrono::steady_clock;

// SOCKS5 (RFC 1928) and its sign-in with a username and a password (RFC 1929).
constexpr u8 Version = 5;
constexpr u8 NoSignIn = 0;
constexpr u8 AccountSignIn = 2;
constexpr u8 AccountVersion = 1;
constexpr u8 ConnectCommand = 1;
constexpr u8 Ipv4Address = 1;
constexpr u8 NameAddress = 3;
constexpr u8 Ipv6Address = 4;
constexpr size_t Ipv4Size = 4;
constexpr size_t Ipv6Size = 16;
constexpr size_t PortSize = 2;
constexpr size_t LongestName = 255;

// A dead proxy must not raise SIGPIPE in the emulator.
#ifdef MSG_NOSIGNAL
constexpr int SendFlags = MSG_NOSIGNAL;
#else
constexpr int SendFlags = 0;
#endif

void Close(Socket socket) {
#ifdef _WIN32
    ::closesocket(socket);
#else
    ::close(socket);
#endif
}

bool SetBlocking(Socket socket, bool blocking) {
#ifdef _WIN32
    u_long mode = blocking ? 0 : 1;
    return ::ioctlsocket(socket, FIONBIO, &mode) == 0;
#else
    const int flags = ::fcntl(socket, F_GETFL, 0);
    return flags != -1 &&
           ::fcntl(socket, F_SETFL, blocking ? flags & ~O_NONBLOCK : flags | O_NONBLOCK) != -1;
#endif
}

// The last call on a socket that does not block has to be waited for.
bool Pending() {
#ifdef _WIN32
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EINPROGRESS || errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

// Waits until the socket can be written or read, or has failed, which the call that follows
// reports. False once the deadline has passed.
bool Wait(Socket socket, bool to_write, Clock::time_point deadline) {
    for (;;) {
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (left <= 0) {
            return false;
        }
#ifdef _WIN32
        // A connection that failed shows among the exceptions only.
        fd_set wanted;
        FD_ZERO(&wanted);
        FD_SET(socket, &wanted);
        fd_set failed = wanted;
        const timeval time{static_cast<long>(left / 1000), static_cast<long>(left % 1000 * 1000)};
        return ::select(0, to_write ? nullptr : &wanted, to_write ? &wanted : nullptr, &failed,
                        &time) > 0;
#else
        pollfd entry{socket, static_cast<short>(to_write ? POLLOUT : POLLIN), 0};
        const int ready = ::poll(&entry, 1, static_cast<int>(left));
        if (ready > 0) {
            return true;
        }
        if (ready == 0 || errno != EINTR) {
            return false;
        }
#endif
    }
}

bool Send(Socket socket, const std::vector<u8>& data, Clock::time_point deadline) {
    size_t sent = 0;
    while (sent < data.size()) {
        if (!Wait(socket, true, deadline)) {
            return false;
        }
        const auto count = ::send(socket, reinterpret_cast<const char*>(data.data() + sent),
                                  static_cast<int>(data.size() - sent), SendFlags);
        if (count > 0) {
            sent += static_cast<size_t>(count);
        } else if (!Pending()) {
            return false;
        }
    }
    return true;
}

bool Receive(Socket socket, u8* data, size_t size, Clock::time_point deadline) {
    size_t received = 0;
    while (received < size) {
        if (!Wait(socket, false, deadline)) {
            return false;
        }
        const auto count = ::recv(socket, reinterpret_cast<char*>(data + received),
                                  static_cast<int>(size - received), 0);
        if (count > 0) {
            received += static_cast<size_t>(count);
        } else if (count == 0 || !Pending()) {
            return false;
        }
    }
    return true;
}

// A TCP connection to the proxy, at the first of its addresses that takes one. The socket does not
// block.
Socket Reach(const Gr2Port::Settings::Proxy& proxy, Clock::time_point deadline) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* addresses = nullptr;
    if (::getaddrinfo(proxy.host.c_str(), std::to_string(proxy.port).c_str(), &hints, &addresses) !=
            0 ||
        addresses == nullptr) {
        return NoSocket;
    }
    Socket reached = NoSocket;
    for (const addrinfo* address = addresses; address != nullptr && reached == NoSocket;
         address = address->ai_next) {
        const Socket socket =
            ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (socket == NoSocket) {
            continue;
        }
        bool connected = false;
        if (SetBlocking(socket, false)) {
            connected = ::connect(socket, address->ai_addr,
                                  static_cast<socklen_t>(address->ai_addrlen)) == 0;
            if (!connected && Pending() && Wait(socket, true, deadline)) {
                int error = 0;
                socklen_t size = sizeof(error);
                connected = ::getsockopt(socket, SOL_SOCKET, SO_ERROR,
                                         reinterpret_cast<char*>(&error), &size) == 0 &&
                            error == 0;
            }
        }
        if (connected) {
            reached = socket;
        } else {
            Close(socket);
        }
    }
    ::freeaddrinfo(addresses);
    return reached;
}

// What a proxy answers when it makes no connection (RFC 1928, section 6).
std::string_view RefusalName(u8 reply) {
    switch (reply) {
    case 1:
        return "the proxy failed";
    case 2:
        return "the proxy's rules do not allow it";
    case 3:
        return "the proxy cannot reach the network";
    case 4:
        return "the proxy cannot reach the host";
    case 5:
        return "the host refused the connection";
    case 6:
        return "the connection took too long";
    case 7:
        return "the proxy makes no outgoing connections";
    case 8:
        return "the proxy does not take this kind of address";
    default:
        return "the proxy gave an unknown answer";
    }
}

// Signs in to the proxy on socket and has it connect to host:port. Returns why it did not, or
// nothing once the socket carries the connection.
std::string_view Ask(Socket socket, const Gr2Port::Settings::Proxy& proxy, const std::string& host,
                     u16 port, Clock::time_point deadline) {
    constexpr std::string_view NoAnswer = "the proxy did not answer in time";
    constexpr std::string_view NotSocks = "it is not a SOCKS5 proxy";

    if (proxy.username.size() > LongestName || proxy.password.size() > LongestName) {
        return "the username or password is too long for a proxy";
    }
    // The sign-in methods on offer: none, and the account when there is one.
    const bool account = !proxy.username.empty();
    std::vector<u8> out{Version, static_cast<u8>(account ? 2 : 1), NoSignIn};
    if (account) {
        out.push_back(AccountSignIn);
    }
    std::array<u8, 2> chosen{};
    if (!Send(socket, out, deadline) || !Receive(socket, chosen.data(), chosen.size(), deadline)) {
        return NoAnswer;
    }
    if (chosen[0] != Version) {
        return NotSocks;
    }
    if (chosen[1] == AccountSignIn && account) {
        out = {AccountVersion, static_cast<u8>(proxy.username.size())};
        out.insert(out.end(), proxy.username.begin(), proxy.username.end());
        out.push_back(static_cast<u8>(proxy.password.size()));
        out.insert(out.end(), proxy.password.begin(), proxy.password.end());
        std::array<u8, 2> signed_in{};
        if (!Send(socket, out, deadline) ||
            !Receive(socket, signed_in.data(), signed_in.size(), deadline)) {
            return NoAnswer;
        }
        if (signed_in[1] != 0) {
            return "the proxy did not accept the username and password";
        }
    } else if (chosen[1] != NoSignIn) {
        return account ? "the proxy takes no sign-in this build offers"
                       : "the proxy asks for a username and password";
    }

    // An address goes as it is, a name for the proxy to look up.
    out = {Version, ConnectCommand, 0};
    std::array<u8, Ipv6Size> address{};
    if (::inet_pton(AF_INET, host.c_str(), address.data()) == 1) {
        out.push_back(Ipv4Address);
        out.insert(out.end(), address.begin(), address.begin() + Ipv4Size);
    } else if (::inet_pton(AF_INET6, host.c_str(), address.data()) == 1) {
        out.push_back(Ipv6Address);
        out.insert(out.end(), address.begin(), address.end());
    } else if (!host.empty() && host.size() <= LongestName) {
        out.push_back(NameAddress);
        out.push_back(static_cast<u8>(host.size()));
        out.insert(out.end(), host.begin(), host.end());
    } else {
        return "the host's name is too long for a proxy";
    }
    out.push_back(static_cast<u8>(port >> 8));
    out.push_back(static_cast<u8>(port));
    std::array<u8, 4> answer{};
    if (!Send(socket, out, deadline) || !Receive(socket, answer.data(), answer.size(), deadline)) {
        return NoAnswer;
    }
    if (answer[0] != Version) {
        return NotSocks;
    }
    if (answer[1] != 0) {
        return RefusalName(answer[1]);
    }
    // The address the proxy connected from follows, which nothing here needs, and then the
    // connection's own bytes.
    size_t rest = PortSize;
    if (answer[3] == Ipv4Address) {
        rest += Ipv4Size;
    } else if (answer[3] == Ipv6Address) {
        rest += Ipv6Size;
    } else if (answer[3] == NameAddress) {
        u8 length = 0;
        if (!Receive(socket, &length, sizeof(length), deadline)) {
            return NoAnswer;
        }
        rest += length;
    } else {
        return NotSocks;
    }
    std::array<u8, LongestName + PortSize> bound{};
    if (!Receive(socket, bound.data(), rest, deadline)) {
        return NoAnswer;
    }
    return {};
}

} // Anonymous namespace

bool On() {
    return Gr2Port::Settings::ProxyOn(Gr2Port::Settings::Get().proxy);
}

Socket Connect(const std::string& host, u16 port, std::chrono::milliseconds timeout) {
    const Gr2Port::Settings::Proxy proxy = Gr2Port::Settings::Get().proxy;
    const Clock::time_point deadline = Clock::now() + timeout;
    const Socket socket = Reach(proxy, deadline);
    if (socket == NoSocket) {
        LOG_ERROR(Lib_Net, "Proxy {}:{} could not be reached", proxy.host, proxy.port);
        return NoSocket;
    }
    if (const std::string_view failure = Ask(socket, proxy, host, port, deadline);
        !failure.empty()) {
        LOG_ERROR(Lib_Net, "Proxy {}:{} made no connection to {}:{}: {}", proxy.host, proxy.port,
                  host, port, failure);
        Close(socket);
        return NoSocket;
    }
    if (!SetBlocking(socket, true)) {
        Close(socket);
        return NoSocket;
    }
    LOG_DEBUG(Lib_Net, "Connected to {}:{} through proxy {}:{}", host, port, proxy.host,
              proxy.port);
    return socket;
}

} // namespace Libraries::Gr2Online::Proxy
