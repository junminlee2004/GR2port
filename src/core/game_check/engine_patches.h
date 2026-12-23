// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>

#include "common/types.h"

// Patches of the game's buffers, limits and tables, queued before the game loads.
namespace Gr2Port::GamePatches {

/// Queues a patch of the bytes, as hexadecimal digits, at address.
void QueueBytes(u64 address, std::string bytes);

/// The bytes of a word and of a float, as QueueBytes takes them.
std::string WordBytes(u32 bits);
std::string FloatBytes(float value);

/// Grows the views' pools for a frame's draw items, so that no model flickers.
void QueueFramePools();

/// Gives each of a view's lists twice its room.
void QueueGameLimits();

/// Grows the physics world's bodies by the areas' margins at percent, and its heap.
void QueuePhysicsWorld(u32 percent);

/// Grows the blocks for the bones of the menus' plates.
void QueueMenuBones();

/// Raises the limit of cloth records in a frame.
void QueueClothRecords();

/// Skips the call that hangs a gravity slide kick away from 30 fps.
void QueueSlideKick();

/// Grows the photo album and lets the camera shoot past its end.
void QueuePhotoAlbum();

/// Gives the Game Data saves past the 19th their slots. SaveSlots hooks the save list's search to
/// list the held slots, which the walk to a free slot then passes.
void QueueSaveSlots();

/// Fits the photo to the largest square of the scene the stretched window holds: the window's
/// height at wider aspects, its width at narrower ones. 16:9 keeps the game's.
void QueuePhotoSquare(float aspect);

} // namespace Gr2Port::GamePatches
