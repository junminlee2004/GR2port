// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <string_view>

#include <SDL3/SDL.h>

#include "common/logging/log.h"
#include "core/prompt_packs/pad_layout.h"
#include "input/controller.h"
#include "input/selected_pad.h"

#include "graphics/gr2port/settings.h"

namespace PromptPacks {

namespace {

// Valve's pads. Under Steam Input, SDL reports the ids of the pad behind Steam's virtual gamepad.
constexpr Uint16 ValveVendor = 0x28DE;
constexpr Uint16 SteamDeckProduct = 0x1205;
constexpr Uint16 SteamVirtualGamepadProduct = 0x11FF;
constexpr std::array<Uint16, 11> SteamControllerProducts{
    0x1101, 0x1102, 0x1105, 0x1106, 0x1142, 0x1201, 0x1202, 0x1302, 0x1303, 0x1304, 0x1305,
};

// 8BitDo's pads have Xbox letters, but SDL knows no type for them in the modes whose gyro it reads.
constexpr Uint16 EightBitDoVendor = 0x2DC8;

std::string LayoutOfType(SDL_GamepadType type) {
    switch (type) {
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE:
        return "xbox";
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return "switch";
    default:
        return {};
    }
}

std::string LayoutOfValvePad(Uint16 product) {
    if (product == SteamDeckProduct) {
        return "steamdeck";
    }
    if (std::find(SteamControllerProducts.begin(), SteamControllerProducts.end(), product) !=
        SteamControllerProducts.end()) {
        return "steamcontroller";
    }
    // Steam's virtual gamepad without the information of the pad behind it. Steam sets
    // SteamDeck=1 on a Steam Deck, where that pad is most likely the built-in controls.
    const char* deck = SDL_getenv("SteamDeck");
    if (product == SteamVirtualGamepadProduct && deck != nullptr && std::string_view(deck) == "1") {
        return "steamdeck";
    }
    return {};
}

// Whether a connected pad has a gyro sensor.
bool PadHasGyro(SDL_JoystickID id) {
    SDL_Gamepad* const pad = SDL_OpenGamepad(id);
    if (pad == nullptr) {
        return false;
    }
    const bool gyro = SDL_GamepadHasSensor(pad, SDL_SENSOR_GYRO);
    SDL_CloseGamepad(pad);
    return gyro;
}

} // namespace

std::string LayoutOfPad(SDL_JoystickID id) {
    const Uint16 vendor = SDL_GetGamepadVendorForID(id);
    const Uint16 product = SDL_GetGamepadProductForID(id);
    const SDL_GamepadType type = SDL_GetGamepadTypeForID(id);
    std::string layout = vendor == ValveVendor ? LayoutOfValvePad(product) : std::string{};
    if (layout.empty()) {
        layout = LayoutOfType(type);
    }
    if (layout.empty() && vendor == EightBitDoVendor) {
        layout = "xbox";
    }
    // The built-in controls of a Retroid Pocket in their Nintendo layout have Nintendo's prints.
    if (layout.empty() && Input::SendsNintendoPrints(id)) {
        layout = "switch";
    }
    // A pad of an unknown vendor may name its layout: a Retroid Pocket's Xbox layout does.
    const char* const name = SDL_GetGamepadNameForID(id);
    if (layout.empty() && type == SDL_GAMEPAD_TYPE_STANDARD && name != nullptr &&
        std::string_view{name}.find("Xbox") != std::string_view::npos) {
        layout = "xbox";
    }
    const char* type_name = SDL_GetGamepadStringForType(type);
    LOG_INFO(Input, "Pad {:04x}:{:04x} ({}): button prompt layout \"{}\"", vendor, product,
             type_name != nullptr ? type_name : "unknown", layout);
    return layout;
}

std::string PadLayout(SDL_JoystickID id) {
    const std::string layout = LayoutOfPad(id);
    return layout.empty() ? "off" : layout;
}

std::string ConnectedPadLayout(bool* gyro) {
    if (gyro != nullptr) {
        *gyro = false;
    }
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        LOG_WARNING(Input, "Cannot check the pad type: {}", SDL_GetError());
        return "off";
    }
    SDL_UpdateJoysticks();
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    std::string layout;
    if (ids == nullptr || count == 0) {
        layout = "keyboard";
#ifdef __ANDROID__
        if (Gr2Port::Settings::Get().on_screen.on) {
            layout = "touchscreen";
        }
#endif
    }
    if (ids != nullptr) {
        const std::string picked = Input::SelectedPad::Guid();
        const auto chosen = std::find_if(ids, ids + count, [&](SDL_JoystickID id) {
            return !picked.empty() && Input::SelectedPad::GuidOf(id) == picked;
        });
        SDL_JoystickID pad = 0;
        if (chosen != ids + count) {
            pad = *chosen;
            layout = LayoutOfPad(pad);
        } else {
            for (int i = 0; i < count && layout.empty(); ++i) {
                pad = ids[i];
                layout = LayoutOfPad(pad);
            }
        }
        if (gyro != nullptr && pad != 0) {
            *gyro = PadHasGyro(pad);
        }
        SDL_free(ids);
    }
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    return layout.empty() ? "off" : layout;
}

} // namespace PromptPacks
