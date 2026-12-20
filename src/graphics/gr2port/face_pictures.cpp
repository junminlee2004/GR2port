// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/face_pictures.h"
#include "graphics/gr2port/hooks.h"

namespace Gr2Port::FacePictures {

namespace {

// What an animation writes: the joints' places, constants, the channels, and the flags of what was
// written. Joints at 0 are left out.
struct Output {
    void* joints;
    void* constants;
    float* channels;
    void* unused;
    u32* flags;
    void* more;
};
using SampleFunction = void PS4_SYSV_ABI (*)(float time, const u8* animation, const u8* skeleton,
                                             Output* output);

// FUN_014eea30's call of FUN_007a24d0(time, animation, skeleton, output), which every animated
// character goes through.
constexpr Hooks::Entry SampleCall{0x14eeaa1, 5, {0xe8, 0x2a, 0x3a, 0x2b, 0xff}};
constexpr VAddr SampleNext = 0x14eeaa6;
constexpr VAddr Sample = 0x7a24d0;

// The animation's keys per second, the skeleton's count of channels and the offset, from its own
// place, of the hashes of their names.
constexpr u32 AnimationRate = 8;
constexpr u32 SkeletonChannels = 0x12;
constexpr u32 SkeletonChannelNames = 0x24;

// The hashes of face_texture_id and face_shape_id.
constexpr u32 EyePicture = 0xff184ed0;
constexpr u32 MouthMesh = 0x704d8642;

constexpr u32 MostChannels = 512;
// A time this close before a key, in keys, is at the key.
constexpr float KeySlack = 0.005f;

constexpr size_t StubBytes = 32;

VAddr g_module_base = 0;

template <typename T>
T Field(const u8* object, u32 offset) {
    T value;
    std::memcpy(&value, object + offset, sizeof(value));
    return value;
}

void PS4_SYSV_ABI SampleAtKeys(float time, const u8* animation, const u8* skeleton,
                               Output* output) {
    const auto sample =
        reinterpret_cast<SampleFunction>(const_cast<u8*>(Hooks::Code(g_module_base, Sample)));
    Core::Recompiled::Call(sample, time, animation, skeleton, output);
    const float rate = Field<float>(animation, AnimationRate);
    const float keys = time * rate;
    const float key = std::floor(keys + KeySlack);
    const u32 count = Field<u16>(skeleton, SkeletonChannels);
    if (output->channels == nullptr || !(keys > 0.0f) || key == keys || count > MostChannels) {
        return;
    }
    const u8* const names =
        skeleton + SkeletonChannelNames + Field<u32>(skeleton, SkeletonChannelNames);
    std::array<u32, 2> found{};
    size_t faces = 0;
    for (u32 i = 0; i < count && faces < found.size(); i++) {
        const u32 name = Field<u32>(names, i * sizeof(u32));
        if (name == EyePicture || name == MouthMesh) {
            found[faces++] = i;
        }
    }
    if (faces == 0) {
        return;
    }
    alignas(32) static thread_local std::array<float, MostChannels> channels;
    Output at_key{*output};
    at_key.joints = nullptr;
    at_key.channels = channels.data();
    Core::Recompiled::Call(sample, key / rate, animation, skeleton, &at_key);
    for (size_t i = 0; i < faces; i++) {
        output->channels[found[i]] = channels[found[i]];
    }
}

} // namespace

bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    g_module_base = module_base;
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the faces' hook");
        return false;
    }
    const void* stub = c.getCurr();
    c.mov(rax, reinterpret_cast<u64>(&SampleAtKeys));
    c.call(rax);
    c.jmp(Hooks::Code(module_base, SampleNext));
    if (Hooks::Replace(module_base, SampleCall, c, capacity, stub) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the faces' animation is not the expected code");
        return false;
    }
    return true;
}

} // namespace Gr2Port::FacePictures
