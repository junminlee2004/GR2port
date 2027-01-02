// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The occlusion's depth levels, for a program that declares scene_depth and character_depth and
// defines LEVELS_SET, the set of the levels (world.cpp's g_depth_level_layout).

// The levels from 1, of half the frame's size, to 5.
layout(set = LEVELS_SET, binding = 1, r32f) uniform writeonly image2D level_images[5];

// The pixels of a quad in textureGather's order.
const ivec2 GatherOffsets[4] = ivec2[4](ivec2(0, 1), ivec2(1, 1), ivec2(1, 0), ivec2(0, 0));

// The game's depth mips for its SSAO (CS 0x1c24124): a texel reads the nearer of the world's and
// the characters' full depths at its place scaled by the level, one pixel along each axis by the
// other axis's parity. A frame lies in the images' top left (Dynamic Resolution). A write past a
// level's edge does nothing.
void WriteLevel(int level, ivec2 texel, ivec2 frame_size) {
    const ivec2 source = min((texel << level) + (texel.yx & ivec2(1)), frame_size - ivec2(1));
    const float depth =
        max(texelFetch(scene_depth, source, 0).r, texelFetch(character_depth, source, 0).r);
    imageStore(level_images[level - 1], texel, vec4(depth));
}

// Every level, by a program of groups of 16x16 threads over level 1. nearest holds the nearer
// depths of the four pixels under the thread's texel, as textureGather gives them: one of them is
// level 1's. A group's first 64 threads also write its 8x8 texels of level 2, and the next 16, 4
// and 1 those of levels 3 to 5, so that all reads fall among the group's pixels.
void WriteLevels(vec4 nearest, ivec2 frame_size) {
    const ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 source = min(2 * texel + (texel.yx & ivec2(1)), frame_size - ivec2(1)) - 2 * texel;
    const vec2 row = source.y > 0 ? nearest.xy : nearest.wz;
    imageStore(level_images[0], texel, vec4(source.x > 0 ? row.y : row.x));
    const ivec2 group = ivec2(gl_WorkGroupID.xy);
    const int thread = int(gl_LocalInvocationIndex);
    if (thread < 64) {
        WriteLevel(2, 8 * group + ivec2(thread & 7, thread >> 3), frame_size);
    } else if (thread < 80) {
        WriteLevel(3, 4 * group + ivec2(thread & 3, (thread >> 2) & 3), frame_size);
    } else if (thread < 84) {
        WriteLevel(4, 2 * group + ivec2(thread & 1, (thread >> 1) & 1), frame_size);
    } else if (thread == 84) {
        WriteLevel(5, group, frame_size);
    }
}
