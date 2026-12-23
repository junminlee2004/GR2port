// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What the pixel programs that demote share: with EndHelperBranches set, a wave whose pixels are
// all helpers after a demote returns there. AMD's proprietary compiler runs the rest of such a
// program with no lane on, and a texture read by a per-pixel handle there takes a stale handle, or
// the GPU hangs.

#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_vote : require

layout(constant_id = 0) const bool EndHelperBranches = false;

// A vote, whose test AMD's proprietary compiler makes in scalar code, which runs with no lane on.
bool HelpersOnly() {
    return EndHelperBranches && subgroupAll(helperInvocationEXT());
}
