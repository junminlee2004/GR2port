// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <mutex>
#include <SDL3/SDL_gamepad.h>

#include "common/types.h"
#include "core/emulator_settings.h"
#include "input/selected_pad.h"

namespace Input::SelectedPad {

namespace {

std::mutex g_mutex;
std::string g_picked;

} // namespace

std::string Guid() {
    {
        std::scoped_lock lock{g_mutex};
        if (!g_picked.empty()) {
            return g_picked;
        }
    }
    return EmulatorSettings.GetDefaultControllerId();
}

void Set(std::string guid) {
    std::scoped_lock lock{g_mutex};
    g_picked = std::move(guid);
}

std::string GuidOf(SDL_JoystickID id) {
    char text[33]{};
    SDL_GUIDToString(SDL_GetGamepadGUIDForID(id), text, sizeof(text));
    return text;
}

std::string NameOf(SDL_JoystickID id) {
    constexpr u16 SonyVendor = 0x054C;
    if (SDL_GetGamepadVendorForID(id) == SonyVendor) {
        switch (SDL_GetGamepadProductForID(id)) {
        case 0x0268:
            return "DUALSHOCK 3 Wireless Controller";
        case 0x05C4: // The first model.
        case 0x09CC: // The second model.
        case 0x0BA0: // Sony's USB wireless adapter.
            return "DUALSHOCK 4 Wireless Controller";
        case 0x0CE6:
            return "DualSense Wireless Controller";
        case 0x0DF2:
            return "DualSense Edge Wireless Controller";
        default:
            break;
        }
    }
    const char* const name = SDL_GetGamepadNameForID(id);
    return name != nullptr ? name : "";
}

} // namespace Input::SelectedPad
