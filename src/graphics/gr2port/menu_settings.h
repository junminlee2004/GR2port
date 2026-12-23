// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <span>
#include <string>
#include <vector>

#include "common/types.h"

namespace Gr2Port::Settings {
struct Values;
}

// The settings of the Graphics Settings page, which Android's launcher shows as well: their
// captions, choices and tips, in English.
namespace Gr2Port::MenuSettings {

/// A setting's effect on GPU time, video memory or CPU time between its cheapest and its costliest
/// choice: Minor under 2% of the PS4 Original preset's frame time or 32 MB, Moderate under 10% or
/// 256 MB. Unrated leaves the effects out of the tip.
enum class Effect : u8 {
    Unrated,
    NoEffect,
    Minor,
    Moderate,
    Major,
};
/// A setting's effects on the GPU, the video memory and the CPU.
using Effects = std::array<Effect, 3>;

/// A setting of the page. With custom_last its last choice, Custom, only shows. If available gives
/// false for the values, the setting shows disabled and keeps its choice.
struct Setting {
    const char* label;
    std::vector<std::string> (*names)(const Settings::Values& values);
    int (*get)(const Settings::Values& values);
    void (*set)(Settings::Values& values, int choice);
    const char* tip;
    Effects effects;
    bool custom_last = false;
    bool (*available)(const Settings::Values& values) = nullptr;
};

/// Every setting, in the page's order.
std::span<const Setting> All();

/// How many settings, from the first, the page and the launcher list: all, or without Turnip all
/// but Android's Max GPU Clock.
int ListedCount();

/// Whether a player can change the setting with values; otherwise it shows disabled.
bool Available(const Setting& setting, const Settings::Values& values);

/// How many of a setting's choices a player can pick: all but the Preset's last, Custom.
int CycleCount(const Setting& setting, const Settings::Values& values);

/// Renderer: the vendor of its GPU, which decides whether the page offers DLSS.
void SetGpuVendor(u32 vendor);

#ifdef __ANDROID__
/// Whether Turnip draws: the launcher tells before the game starts, then the renderer's device.
/// Only then Max GPU Clock is listed.
void SetTurnip(bool draws);
#endif

} // namespace Gr2Port::MenuSettings
