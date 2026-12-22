// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The occlusion's depth levels, for a program that declares scene_depth and character_depth and
// defines LEVELS_SET, the set of the levels (world.cpp's g_depth_level_layout).

// The levels from 1 to 5.
layout(set = LEVELS_SET, binding = 1, r32f) uniform writeonly image2D level_images[5];

// The game's depth mips for its SSAO (CS 0x1c24124): a texel of a level reads the full depth, the
// nearer of the world and the characters, at its place scaled by the level, one pixel along each
// axis by the other axis's parity. The frame's size and the texels of its first level lie in the
// top left of the images: Dynamic Resolution draws a frame there.
void WriteLevel(int level, ivec2 texel, ivec2 frame_size, ivec2 level_size) {
    if (any(greaterThanEqual(texel, max(level_size >> (level - 1), ivec2(1))))) {
        return;
    }
    const ivec2 source = min((texel << level) + (texel.yx & ivec2(1)), frame_size - ivec2(1));
    const float depth =
        max(texelFetch(scene_depth, source, 0).r, texelFetch(character_depth, source, 0).r);
    imageStore(level_images[level - 1], texel, vec4(depth));
}

// Every level, by a program of groups of 16x16 threads over the first one: a group's threads write
// its 16x16 texels of the first level, and its first 64, next 16, next 4 and next one also write
// the 8x8, 4x4, 2x2 and one texels of the levels above that lie over them. Their reads then fall
// among the pixels the group reads for the first level, where a level on its own reads one pixel in
// many.
void WriteLevels(ivec2 frame_size, ivec2 level_size) {
    WriteLevel(1, ivec2(gl_GlobalInvocationID.xy), frame_size, level_size);
    const ivec2 group = ivec2(gl_WorkGroupID.xy);
    const int thread = int(gl_LocalInvocationIndex);
    if (thread < 64) {
        WriteLevel(2, 8 * group + ivec2(thread & 7, thread >> 3), frame_size, level_size);
    } else if (thread < 80) {
        WriteLevel(3, 4 * group + ivec2(thread & 3, (thread >> 2) & 3), frame_size, level_size);
    } else if (thread < 84) {
        WriteLevel(4, 2 * group + ivec2(thread & 1, (thread >> 1) & 1), frame_size, level_size);
    } else if (thread == 84) {
        WriteLevel(5, group, frame_size, level_size);
    }
}
