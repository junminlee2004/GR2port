// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// With Dynamic Resolution a frame draws into the top left of the scene's images. The rest of them
// holds texels of larger frames.

#ifndef FRAME_TEXEL_GLSL
#define FRAME_TEXEL_GLSL

#include "dynamic_frame.glsl"

// A place in texels for a filtered read: at most the frame's last texel centre where the image is
// larger than the frame, as clamp to edge gives in an image of the frame's size.
vec2 FrameTexel(vec2 place, vec2 frame, vec2 image) {
    if (DynamicFrame == 0u) {
        return place;
    }
    return mix(place, min(place, frame - 0.5), lessThan(frame, image));
}

// A place from 0 to 1 across the frame as a coordinate of an image of image texels, for a filtered
// read.
vec2 ImageCoord(vec2 place, vec2 frame, vec2 image) {
    if (DynamicFrame == 0u) {
        return place;
    }
    return mix(place, FrameTexel(place * frame, frame, image) / image, lessThan(frame, image));
}

#endif
