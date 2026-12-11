// SPDX-FileCopyrightText: Copyright (c) 2024, Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: BSD-3-Clause

// Snapdragon Game Super Resolution 2's constants, which Sgsr2::Record pushes: Qualcomm's uniform
// block without the members GR2port's inputs leave unread. The jitter is in render pixels, +x right
// and +y down; the horizontal field of view is tan(vertical field of view / 2) times width over
// height. GR2port's: the render size's images may be larger than the frame, which Dynamic
// Resolution draws into their top left; imageSizeRcp is one over their size, and renderScale and
// lastRenderScale the share of them this frame and the last drew.
layout(push_constant) uniform Params {
    uvec2 renderSize;
    uvec2 displaySize;
    vec2 renderSizeRcp;
    vec2 displaySizeRcp;
    vec2 jitterOffset;
    float preExposure;
    float cameraFovAngleHor;
    uint reset;
    vec2 imageSizeRcp;
    vec2 renderScale;
    vec2 lastRenderScale;
} params;

// The texel after pos in x and y: in images larger than the frame, the frame's last one past its
// edge, as their clamp to edge gives at the frame's size.
ivec2 NextTexel(ivec2 pos) {
    return mix(pos + 1, min(pos + 1, ivec2(params.renderSize) - 1),
               lessThan(params.renderScale, vec2(1.0)));
}

// A gather's place uv, from 0 to 1 across a frame that drew scale of the images, as their
// coordinate: in images larger than the frame, at most the corner before its last texels, so the
// gather takes none past it.
vec2 GatherCoord(vec2 uv, vec2 scale) {
    highp vec2 frame = scale / params.imageSizeRcp;
    return mix(uv, min(uv * frame, frame - 1.0) * params.imageSizeRcp,
               lessThan(scale, vec2(1.0)));
}
