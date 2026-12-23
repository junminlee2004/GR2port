// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// With Dynamic Resolution a frame draws into the top left of the scene's images. The rest of them
// holds texels of larger frames.

#ifndef FRAME_TEXEL_GLSL
#define FRAME_TEXEL_GLSL

// A place in texels for a filtered read: at most the frame's last texel centre where the image is
// larger than the frame, as clamp to edge gives in an image of the frame's size.
vec2 FrameTexel(vec2 place, vec2 frame, vec2 image) {
    return mix(place, min(place, frame - 0.5), lessThan(frame, image));
}

#endif
