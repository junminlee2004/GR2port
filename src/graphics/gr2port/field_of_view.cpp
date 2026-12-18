// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "graphics/gr2port/capture_math.h"
#include "graphics/gr2port/field_of_view.h"
#include "graphics/gr2port/hooks.h"
#include "graphics/gr2port/settings.h"

namespace Gr2Port::FieldOfView {

namespace {

// FUN_015d7100, the camera manager's frame in r15: after FUN_015edda0 blends the cameras into the
// output at +0x1d0, mov eax, [r15 + 0x1d0]; mov [r14], eax keeps its field of view at +0x20, where
// the next frame's blend starts. eax, r14, xmm0 and the flags are written before they are read.
constexpr Hooks::Entry Output{
    0x15d93f9, 10, {0x41, 0x8b, 0x87, 0xd0, 0x01, 0x00, 0x00, 0x41, 0x89, 0x06}};
constexpr u64 OutputFieldOfView = 0x1d0;

// FUN_014cf0e0(aspect, matrix, parameters) builds a projection: vbroadcastss xmm3, [rsi] loads
// the parameters' field of view. It writes no general register.
constexpr Hooks::Entry Projection{0x14cf0e0, 5, {0xc4, 0xe2, 0x79, 0x18, 0x1e}};

// The returns of the calls that serve the Lua Query bindings scripts wait on for an object to
// leave the view. calcInSightAngleRatioGameObject calls FUN_014cf0e0 itself;
// calcInSightRatioGameObject and calcInSightRatioSphere call FUN_010e17a0, whose rbp frame holds
// their return while it calls FUN_014cf0e0.
constexpr VAddr AngleQueryReturn = 0x13ace66;
constexpr VAddr BoxProjectionReturn = 0x10e1a5c;
constexpr VAddr ObjectQueryReturn = 0x13ad15c;
constexpr VAddr SphereQueryReturn = 0x13ad2e5;

// The event camera node that holds the view, 0 for none. FUN_009cf860 sets it when a timeline or
// a script switches to its camera, and the node's release clears it.
constexpr VAddr EventCamera = 0x1ec3b20;

// FUN_00d6a470(effect, matrix) moves an effect: a model, where its word +0x38 is 0x811c9dc5, or
// else the particle system *(*(effect + 0x30) + 0x28), which FUN_014ab970 places by its one emitter
// *(system + 0x20) (FUN_014a6990 makes the two together). The camera manager's frame moves each of
// its screen effects with the camera in the call that returns at 0x15da344, after its stub.
constexpr Hooks::Entry MoveEffect{0xd6a470, 6, Hooks::FramePrologue};
constexpr VAddr ScreenEffectMoved = 0x15da344;
constexpr u64 EffectModel = 0x38;
constexpr u32 ModelMark = 0x811c9dc5;
constexpr u64 EffectParticles = 0x30;
constexpr u64 ParticlesSystem = 0x28;
constexpr u64 SystemEmitter = 0x20;

// The game's frame data, DAT_01f20930: its frame's number +0xc69c, which FUN_01421f60 writes into
// the view it fills after the camera manager's frame (+0x1070), with the field of view (+0x128).
constexpr VAddr FrameData = 0x1f20930;
constexpr u64 FrameNumber = 0xc69c;
constexpr u64 ViewFrameNumber = 0x1070;
constexpr u64 ViewFieldOfView = 0x128;

// The two stubs and their data.
constexpr size_t StubBytes = 256;

// The scale, and the last field of view the manager's stub wrote with the game's own it replaced.
// The stubs read and write it; Set writes the scale.
struct FieldOfViews {
    float scale = 1.0f;
    float scaled = 0.0f;
    float own = 0.0f;
};
FieldOfViews g_field_of_views;
static_assert(std::atomic_ref<float>::is_always_lock_free);

// The screen effects the camera manager moved in a frame, with the field of view the manager's
// stub last wrote and the game's own it replaced, kept by the frame's number. The game's thread
// writes a frame's record in that frame; the draw thread reads it while it draws the frame's view,
// before the game's thread is four frames on. frame is invalid while the record changes.
constexpr u32 InvalidFrame = ~0u;
struct MovedEffects {
    std::atomic<u32> frame{InvalidFrame};
    std::atomic<u32> count{0};
    std::array<std::atomic<VAddr>, MaxScreenEffects> emitters{};
    std::atomic<float> scaled{0.0f};
    std::atomic<float> own{0.0f};
};
std::array<MovedEffects, 4> g_moved_effects;
VAddr g_screen_effect_moved = 0;
VAddr g_frame_data = 0;

void PS4_SYSV_ABI OnMoveEffect(u32, const Hooks::Registers* registers, u64) {
    using Capture::Load;
    if (registers->ret != g_screen_effect_moved) {
        return;
    }
    const VAddr effect = registers->rdi;
    const VAddr particles =
        Load<u32>(effect + EffectModel) != ModelMark ? Load<VAddr>(effect + EffectParticles) : 0;
    const VAddr system = particles != 0 ? Load<VAddr>(particles + ParticlesSystem) : 0;
    const VAddr emitter = system != 0 ? Load<VAddr>(system + SystemEmitter) : 0;
    if (emitter == 0) {
        return;
    }
    const u32 frame = Load<u32>(Load<VAddr>(g_frame_data) + FrameNumber);
    MovedEffects& moved = g_moved_effects[frame % g_moved_effects.size()];
    if (moved.frame.load(std::memory_order_relaxed) != frame) {
        moved.frame.store(InvalidFrame, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        moved.count.store(0, std::memory_order_relaxed);
        moved.scaled.store(g_field_of_views.scaled, std::memory_order_relaxed);
        moved.own.store(g_field_of_views.own, std::memory_order_relaxed);
        moved.frame.store(frame, std::memory_order_release);
    }
    const u32 count = moved.count.load(std::memory_order_relaxed);
    if (count < MaxScreenEffects) {
        moved.emitters[count].store(emitter, std::memory_order_relaxed);
        moved.count.store(count + 1, std::memory_order_release);
    }
}

} // namespace

bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    using namespace Xbyak::util;
    const auto game = [module_base](VAddr address) {
        return module_base + address - Hooks::CodeBase;
    };
    if (capacity - c.getSize() < StubBytes) {
        LOG_ERROR(Render_Vulkan, "GR2port: no room for the hook of the field of view");
        return false;
    }
    Set(Settings::Get().graphics.field_of_view);
    const u64 views = reinterpret_cast<u64>(&g_field_of_views);

    // The manager's output takes the scaled field of view unless an event camera holds the view.
    Xbyak::Label output_back;
    const void* output = c.getCurr();
    c.mov(eax, dword[r15 + OutputFieldOfView]);
    c.mov(dword[r14], eax);
    c.mov(r14, game(EventCamera));
    c.cmp(qword[r14], 0);
    c.jne(output_back);
    c.mov(r14, views);
    c.vmovd(xmm0, eax);
    c.vmulss(xmm0, xmm0, dword[r14 + offsetof(FieldOfViews, scale)]);
    c.vmovss(dword[r15 + OutputFieldOfView], xmm0);
    c.vmovss(dword[r14 + offsetof(FieldOfViews, scaled)], xmm0);
    c.mov(dword[r14 + offsetof(FieldOfViews, own)], eax);
    c.L(output_back);
    c.jmp(reinterpret_cast<const void*>(game(Output.address + Output.size)));

    // A script's query of the view projects with the game's own field of view where the
    // parameters hold the scaled one.
    Xbyak::Label query, own, angle_query, box_projection, object_query, sphere_query;
    const void* projection = c.getCurr();
    c.push(rax);
    c.mov(rax, qword[rsp + 8]);
    c.cmp(rax, qword[rip + angle_query]);
    c.je(query);
    c.cmp(rax, qword[rip + box_projection]);
    c.jne(own);
    c.mov(rax, qword[rbp + 8]);
    c.cmp(rax, qword[rip + object_query]);
    c.je(query);
    c.cmp(rax, qword[rip + sphere_query]);
    c.jne(own);
    c.L(query);
    c.mov(rax, views);
    c.push(rcx);
    c.mov(ecx, dword[rsi]);
    c.cmp(ecx, dword[rax + offsetof(FieldOfViews, scaled)]);
    c.pop(rcx);
    c.jne(own);
    c.vbroadcastss(xmm3, dword[rax + offsetof(FieldOfViews, own)]);
    c.pop(rax);
    c.jmp(reinterpret_cast<const void*>(game(Projection.address + Projection.size)));
    c.L(own);
    c.pop(rax);
    c.vbroadcastss(xmm3, dword[rsi]);
    c.jmp(reinterpret_cast<const void*>(game(Projection.address + Projection.size)));
    c.L(angle_query);
    c.dq(game(AngleQueryReturn));
    c.L(box_projection);
    c.dq(game(BoxProjectionReturn));
    c.L(object_query);
    c.dq(game(ObjectQueryReturn));
    c.L(sphere_query);
    c.dq(game(SphereQueryReturn));

    if (Hooks::Replace(module_base, Output, c, capacity, output) != Hooks::Result::Hooked ||
        Hooks::Replace(module_base, Projection, c, capacity, projection) != Hooks::Result::Hooked) {
        LOG_ERROR(Render_Vulkan, "GR2port: the camera's field of view is not the expected code");
        return false;
    }
    g_screen_effect_moved = game(ScreenEffectMoved);
    g_frame_data = game(FrameData);
    if (!Hooks::Hooked(
            Hooks::ObserveEntry(module_base, MoveEffect, c, capacity, &OnMoveEffect, 0))) {
        LOG_ERROR(Render_Vulkan, "GR2port: the move of an effect is not the expected code");
        return false;
    }
    return true;
}

ScreenEffects ScreenEffectsOf(VAddr view) {
    using Capture::Load;
    const u32 frame = Load<u32>(view + ViewFrameNumber);
    const MovedEffects& moved = g_moved_effects[frame % g_moved_effects.size()];
    if (moved.frame.load(std::memory_order_acquire) != frame) {
        return {};
    }
    ScreenEffects effects;
    const u32 count = std::min<u32>(moved.count.load(std::memory_order_acquire), MaxScreenEffects);
    for (u32 i = 0; i < count; i++) {
        effects.emitters[i] = moved.emitters[i].load(std::memory_order_relaxed);
    }
    const float scaled = moved.scaled.load(std::memory_order_relaxed);
    const float own = moved.own.load(std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_acquire);
    // The view's field of view is the one the stub wrote in place of the game's own, or another
    // camera's.
    const float field_of_view = Load<float>(view + ViewFieldOfView);
    if (moved.frame.load(std::memory_order_relaxed) != frame || count == 0 ||
        field_of_view != scaled || own == scaled || !(own > 0.0f)) {
        return {};
    }
    effects.scale = std::tan(0.5f * field_of_view) / std::tan(0.5f * own);
    return effects;
}

void Set(u32 percent) {
    std::atomic_ref<float>(g_field_of_views.scale)
        .store(static_cast<float>(percent) / 100.0f, std::memory_order_relaxed);
}

float Scale() {
    return std::atomic_ref<float>(g_field_of_views.scale).load(std::memory_order_relaxed);
}

} // namespace Gr2Port::FieldOfView
