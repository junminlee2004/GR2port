// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The clip history that character.vert and enemy_motion.vert write.

// A vertex's place in the clip history: x, y and w of its clip position, and its motion on the
// screen over the step to it in two halves (character.vert's ScreenMotion), or UnknownMotion,
// which the enemy programs always leave.
struct ClipEntry {
    vec3 clip;
    uint motion;
};
layout(buffer_reference, std430, buffer_reference_align = 16) buffer ClipHistory {
    ClipEntry entries[];
};
const uint UnknownMotion = 0xffffffffu;
// A draw without a place in the clip history.
const uint NoClipHistory = 0xffffffffu;
// Where the last frame's clip positions are found (renderer.cpp): where the camera alone moved
// them, in its clip history, or where they are.
const uint LastClipCamera = 0u;
const uint LastClipKept = 1u;
const uint LastClipHeld = 2u;
