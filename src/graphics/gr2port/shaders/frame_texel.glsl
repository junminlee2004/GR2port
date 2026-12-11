// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// With Dynamic Resolution a frame draws into the top left of the scene's images, which then hold
// more texels than it, left from larger frames.

#ifndef FRAME_TEXEL_GLSL
#define FRAME_TEXEL_GLSL

// A place in texels, for a filtered read of a frame of frame texels in images of image texels: at
// most the frame's last texel centre where the images are larger, as their clamp to edge gives at
// the frame's size.
vec2 FrameTexel(vec2 place, vec2 frame, vec2 image) {
    return mix(place, min(place, frame - 0.5), lessThan(frame, image));
}

#endif
