// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <string_view>
#include "common/elf_info.h"

namespace Common {

/// Whether the running title is Gravity Rush 2, any release.
inline bool IsGravityRush2() {
    static constexpr std::array<std::string_view, 7> serials = {
        "CUSA03694", "CUSA04943", "CUSA04934", "CUSA00547", "PCJS50010", "PCAS00079", "CUSA04935",
    };
    return std::ranges::contains(serials, ElfInfo::Instance().GameSerial());
}

} // namespace Common
