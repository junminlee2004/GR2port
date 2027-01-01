// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <span>
#include <string_view>
#include <SDL3/SDL_gamepad.h>

#include "common/types.h"

namespace Libraries::AudioOut {
struct PortOut;
}

/// Plays the pad speaker port on a DualShock 4 or DualSense. On Bluetooth the pad has no audio
/// device on PC: the sound goes into its own HID output reports. By cable it has one, which plays
/// on the headphone jack, even an empty one, until a HID report routes it to the speaker.
namespace Input::PadSpeaker {

/// Opens a stream to a Sony pad. Other pads get none.
void Attach(SDL_Gamepad* pad);
/// Closes the pad's stream, before SDL closes the pad.
void Detach(SDL_Gamepad* pad);
/// Detaches every pad before the game ends. Wired pads play on their headphone jack again, for the
/// next program.
void DetachAll();

/// Sends a pad speaker port's buffer to its user's pad. Returns false when the port plays on its
/// own audio device instead.
bool Output(const Libraries::AudioOut::PortOut& port);

/// The launcher's speaker test: plays mono samples at 48 kHz on the pad's stream, in place of any
/// not played yet. Returns false when the pad has no stream or the port would play on device.
bool Play(SDL_Gamepad* pad, std::string_view device, std::span<const float> samples);

/// SDL_RumbleGamepad and SDL_SetGamepadLED. A DualShock 4 that plays sound takes them in its
/// stream's reports, since SDL's reports turn its speaker off.
bool Rumble(SDL_Gamepad* pad, u16 low, u16 high, u32 duration_ms);
bool SetLed(SDL_Gamepad* pad, u8 r, u8 g, u8 b);

} // namespace Input::PadSpeaker
