// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <string_view>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/stand_ins.h"

namespace Gr2Port::StandIns {

namespace {

// The start of an NpcGenerator, which starts the person it has made.
constexpr Hooks::Entry Start{0x10e4950, 6, Hooks::FramePrologue};

// An NpcGenerator: the person's type, a string, and the person's puppet. A puppet: the alpha that
// the scripts' setAlpha sets.
constexpr u64 Type = 0x440;
constexpr u64 Puppet = 0x4a0;
constexpr u64 Alpha = 0x434;

void PS4_SYSV_ABI OnStart(u32, const Hooks::Registers* registers, u64) {
    const VAddr generator = registers->rdi;
    const VAddr puppet = *reinterpret_cast<const VAddr*>(generator + Puppet);
    const std::string_view type = reinterpret_cast<const char*>(generator + Type);
    if (puppet != 0 && type == "no_model") {
        *reinterpret_cast<float*>(puppet + Alpha) = 0.0f;
    }
}

} // namespace

bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    if (!Hooks::Hooked(Hooks::ObserveEntry(module_base, Start, c, capacity, &OnStart, 0))) {
        LOG_ERROR(Render_Vulkan, "GR2port: the start of a person is not the expected code");
        return false;
    }
    return true;
}

} // namespace Gr2Port::StandIns
