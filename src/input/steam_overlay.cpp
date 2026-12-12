// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include "input/steam_overlay.h"

#if defined(__linux__) && !defined(__ANDROID__)
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <SDL3/SDL_events.h>
#include <dlfcn.h>
#include <poll.h>
#include <xcb/xcb.h>
#include "common/logging/log.h"
#include "common/thread.h"
#include "common/types.h"
#include "input/input_handler.h"
#endif

namespace Input::SteamOverlay {

#if defined(__linux__) && !defined(__ANDROID__)
namespace {

// libxcb's functions, from the library loaded at run time: GR2port does not link it.
struct Xcb {
    decltype(&xcb_connect) connect;
    decltype(&xcb_disconnect) disconnect;
    decltype(&xcb_connection_has_error) has_error;
    decltype(&xcb_get_setup) get_setup;
    decltype(&xcb_setup_roots_iterator) roots;
    decltype(&xcb_intern_atom) intern_atom;
    decltype(&xcb_intern_atom_reply) intern_atom_reply;
    decltype(&xcb_get_property) get_property;
    decltype(&xcb_get_property_reply) get_property_reply;
    decltype(&xcb_get_property_value) property_value;
    decltype(&xcb_get_property_value_length) property_length;
    decltype(&xcb_query_tree) query_tree;
    decltype(&xcb_query_tree_reply) query_tree_reply;
    decltype(&xcb_query_tree_children) children;
    decltype(&xcb_query_tree_children_length) children_length;
    decltype(&xcb_change_window_attributes) change_attributes;
    decltype(&xcb_flush) flush;
    decltype(&xcb_get_file_descriptor) file_descriptor;
    decltype(&xcb_poll_for_event) poll_for_event;
};

std::optional<Xcb> LoadXcb() {
    void* const library = dlopen("libxcb.so.1", RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        return std::nullopt;
    }
    Xcb xcb;
    bool found = true;
    const auto load = [&](auto& function, const char* name) {
        function =
            reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(library, name));
        found = found && function != nullptr;
    };
    load(xcb.connect, "xcb_connect");
    load(xcb.disconnect, "xcb_disconnect");
    load(xcb.has_error, "xcb_connection_has_error");
    load(xcb.get_setup, "xcb_get_setup");
    load(xcb.roots, "xcb_setup_roots_iterator");
    load(xcb.intern_atom, "xcb_intern_atom");
    load(xcb.intern_atom_reply, "xcb_intern_atom_reply");
    load(xcb.get_property, "xcb_get_property");
    load(xcb.get_property_reply, "xcb_get_property_reply");
    load(xcb.property_value, "xcb_get_property_value");
    load(xcb.property_length, "xcb_get_property_value_length");
    load(xcb.query_tree, "xcb_query_tree");
    load(xcb.query_tree_reply, "xcb_query_tree_reply");
    load(xcb.children, "xcb_query_tree_children");
    load(xcb.children_length, "xcb_query_tree_children_length");
    load(xcb.change_attributes, "xcb_change_window_attributes");
    load(xcb.flush, "xcb_flush");
    load(xcb.file_descriptor, "xcb_get_file_descriptor");
    load(xcb.poll_for_event, "xcb_poll_for_event");
    if (!found) {
        return std::nullopt;
    }
    return xcb;
}

// A connection to an X display, with the root window of its first screen: Xwayland has one.
struct Display {
    xcb_connection_t* connection;
    xcb_window_t root;
};

std::optional<Display> Open(const Xcb& xcb, const char* name) {
    xcb_connection_t* const connection = xcb.connect(name, nullptr);
    if (xcb.has_error(connection) != 0) {
        xcb.disconnect(connection);
        return std::nullopt;
    }
    return Display{connection, xcb.roots(xcb.get_setup(connection)).data->root};
}

// An atom the display already has, or XCB_ATOM_NONE: gamescope makes every atom read here.
xcb_atom_t Atom(const Xcb& xcb, xcb_connection_t* connection, std::string_view name) {
    xcb_intern_atom_reply_t* const reply = xcb.intern_atom_reply(
        connection, xcb.intern_atom(connection, 1, static_cast<u16>(name.size()), name.data()),
        nullptr);
    const xcb_atom_t atom = reply != nullptr ? reply->atom : XCB_ATOM_NONE;
    std::free(reply);
    return atom;
}

// The first 32-bit value of a window's property, or nothing when the window has none.
std::optional<u32> Cardinal(const Xcb& xcb, xcb_connection_t* connection, xcb_window_t window,
                            xcb_atom_t property) {
    xcb_get_property_reply_t* const reply = xcb.get_property_reply(
        connection,
        xcb.get_property(connection, 0, window, property, XCB_GET_PROPERTY_TYPE_ANY, 0, 1),
        nullptr);
    std::optional<u32> value;
    if (reply != nullptr && reply->format == 32 && xcb.property_length(reply) >= 4) {
        value = *static_cast<const u32*>(xcb.property_value(reply));
    }
    std::free(reply);
    return value;
}

// The gamescope that runs a display and the number it gave that display's Xwayland server, or
// nothing for a display no gamescope runs.
std::optional<std::pair<u32, u32>> GamescopeOf(const Xcb& xcb, const std::string& name) {
    const std::optional<Display> display = Open(xcb, name.c_str());
    if (!display) {
        return std::nullopt;
    }
    xcb_connection_t* const connection = display->connection;
    const xcb_atom_t pid_atom = Atom(xcb, connection, "GAMESCOPE_PID");
    const xcb_atom_t server_atom = Atom(xcb, connection, "GAMESCOPE_XWAYLAND_SERVER_ID");
    std::optional<u32> pid;
    std::optional<u32> server;
    if (pid_atom != XCB_ATOM_NONE && server_atom != XCB_ATOM_NONE) {
        pid = Cardinal(xcb, connection, display->root, pid_atom);
        server = Cardinal(xcb, connection, display->root, server_atom);
    }
    xcb.disconnect(connection);
    if (!pid || !server) {
        return std::nullopt;
    }
    return std::pair{*pid, *server};
}

// Steam's display under the gamescope that runs the game's: the Xwayland server gamescope
// numbers 0, which it starts Steam on. With several servers (STEAM_MULTIPLE_XWAYLANDS) Steam
// starts its games on another one, so the game's display is Steam's only with one.
std::optional<std::string> SteamDisplay(const Xcb& xcb, const std::string& own,
                                        std::pair<u32, u32> game) {
    if (game.second == 0) {
        return own;
    }
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator{"/tmp/.X11-unix", error}) {
        const std::string socket = entry.path().filename().string();
        if (socket.size() < 2 || socket[0] != 'X') {
            continue;
        }
        const std::string name = ":" + socket.substr(1);
        const auto other = GamescopeOf(xcb, name);
        if (other && other->first == game.first && other->second == 0) {
            return name;
        }
    }
    return std::nullopt;
}

struct Watch {
    Xcb xcb;
    Display display;
    xcb_atom_t overlay;
    xcb_atom_t input_focus;
};

std::atomic<bool> g_has_input{false};

void Select(const Watch& watch, xcb_window_t window, u32 mask) {
    watch.xcb.change_attributes(watch.display.connection, window, XCB_CW_EVENT_MASK, &mask);
}

// Whether a window of Steam's overlay asks for the input, which gamescope then gives it: the
// overlay's STEAM_INPUT_FOCUS is not 0 (steamcompmgr.cpp's choice of the input focus).
bool OverlayHasInput(const Watch& watch) {
    const Xcb& xcb = watch.xcb;
    xcb_connection_t* const connection = watch.display.connection;
    xcb_query_tree_reply_t* const tree =
        xcb.query_tree_reply(connection, xcb.query_tree(connection, watch.display.root), nullptr);
    if (tree == nullptr) {
        return false;
    }
    const xcb_window_t* const windows = xcb.children(tree);
    const int count = xcb.children_length(tree);
    bool has_input = false;
    for (int i = 0; i < count && !has_input; i++) {
        has_input = Cardinal(xcb, connection, windows[i], watch.overlay).value_or(0) != 0 &&
                    Cardinal(xcb, connection, windows[i], watch.input_focus).value_or(0) != 0;
    }
    std::free(tree);
    return has_input;
}

void Set(bool has_input) {
    if (g_has_input.exchange(has_input) == has_input) {
        return;
    }
    LOG_INFO(Input, "GR2port: Steam's overlay {} the input", has_input ? "takes" : "gives back");
    SDL_Event event{};
    event.type = SDL_EVENT_STEAM_OVERLAY;
    SDL_PushEvent(&event);
}

// Follows the windows of Steam's display: a new window's properties, and each property change
// of Steam's overlay window.
void Run(Watch watch) {
    Common::SetCurrentThreadName("GR2port:SteamOverlay");
    const Xcb& xcb = watch.xcb;
    xcb_connection_t* const connection = watch.display.connection;
    const int descriptor = xcb.file_descriptor(connection);
    while (true) {
        bool changed = false;
        while (xcb_generic_event_t* const event = xcb.poll_for_event(connection)) {
            switch (event->response_type & 0x7f) {
            case XCB_CREATE_NOTIFY:
                Select(watch, reinterpret_cast<xcb_create_notify_event_t*>(event)->window,
                       XCB_EVENT_MASK_PROPERTY_CHANGE);
                changed = true;
                break;
            case XCB_DESTROY_NOTIFY:
                changed = true;
                break;
            case XCB_PROPERTY_NOTIFY: {
                const xcb_atom_t atom = reinterpret_cast<xcb_property_notify_event_t*>(event)->atom;
                changed = changed || atom == watch.overlay || atom == watch.input_focus;
                break;
            }
            default:
                break;
            }
            std::free(event);
        }
        if (xcb.has_error(connection) != 0) {
            LOG_WARNING(Input, "GR2port: Steam's display closed; the pads no longer follow its "
                               "overlay");
            Set(false);
            return;
        }
        // The replies can bring events in with them, which the descriptor no longer shows.
        if (changed) {
            Set(OverlayHasInput(watch));
            continue;
        }
        xcb.flush(connection);
        pollfd ready{descriptor, POLLIN, 0};
        poll(&ready, 1, -1);
    }
}

} // Anonymous namespace

void Start() {
    const char* const own = std::getenv("DISPLAY");
    if (own == nullptr) {
        return;
    }
    const std::optional<Xcb> xcb = LoadXcb();
    if (!xcb) {
        return;
    }
    const auto game = GamescopeOf(*xcb, own);
    if (!game) {
        return;
    }
    const std::optional<std::string> name = SteamDisplay(*xcb, own, *game);
    if (!name) {
        LOG_WARNING(Input, "GR2port: gamescope runs the game, but Steam's display was not found");
        return;
    }
    const std::optional<Display> display = Open(*xcb, name->c_str());
    if (!display) {
        return;
    }
    const Watch watch{*xcb, *display, Atom(*xcb, display->connection, "STEAM_OVERLAY"),
                      Atom(*xcb, display->connection, "STEAM_INPUT_FOCUS")};
    if (watch.overlay == XCB_ATOM_NONE || watch.input_focus == XCB_ATOM_NONE) {
        xcb->disconnect(display->connection);
        return;
    }
    Select(watch, display->root, XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY);
    xcb_query_tree_reply_t* const tree = xcb->query_tree_reply(
        display->connection, xcb->query_tree(display->connection, display->root), nullptr);
    if (tree != nullptr) {
        const xcb_window_t* const windows = xcb->children(tree);
        for (int i = 0; i < xcb->children_length(tree); i++) {
            Select(watch, windows[i], XCB_EVENT_MASK_PROPERTY_CHANGE);
        }
        std::free(tree);
    }
    Set(OverlayHasInput(watch));
    LOG_INFO(Input, "GR2port: the pads pause while Steam's overlay on display {} has the input",
             *name);
    std::thread{Run, watch}.detach();
}

bool HasInput() {
    return g_has_input.load(std::memory_order_relaxed);
}
#else
void Start() {}

bool HasInput() {
    return false;
}
#endif

} // namespace Input::SteamOverlay
