// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string_view>

struct SDL_Window;

// A bad dump hangs on a black screen after Episode 4, once the movie of the Banga fleet's arrival
// at Jirga Para Lhao ends. If the game draws no world in the minute after that movie, the player is
// told to dump the game again and the game closes. The title screen plays the movie behind its
// menus too, with its own movie open; that play does not count.
namespace Gr2Port::GameCheck::ArrivalHang {

/// Game thread: a movie player opened the movie at path.
void OnMovieOpened(const void* player, std::string_view path);

/// Game thread: a movie player closed.
void OnMovieClosed(const void* player);

/// Draw thread: the frame graph runs, so the frame draws the world.
void OnWorldFrame();

/// Main thread, on SDL_EVENT_BAD_DUMP: tells the player the game files are bad.
void Tell(SDL_Window* window);

} // namespace Gr2Port::GameCheck::ArrivalHang
