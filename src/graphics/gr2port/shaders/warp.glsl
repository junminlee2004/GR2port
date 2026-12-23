// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What Motion Warp (frame_generation_warp.frag) and the compute passes before it
// (frame_generation_glow.comp and frame_generation_ground.comp) share.

#include "scene.glsl"
#include "view_place.glsl"
#include "warp_carried.glsl"

layout(set = 0, binding = 0) uniform sampler2D picture;
layout(set = 0, binding = 1) uniform sampler2D near;
layout(set = 0, binding = 2) uniform sampler2D tiles;
// What the Character list drew of the generated frame.
layout(set = 0, binding = 3, rgba8) uniform readonly image2D characters_drawn;
// Where the Character list's surfaces are around each tile (frame_generation_tiles.comp).
layout(set = 0, binding = 4) uniform sampler2D tile_lists;
layout(set = 0, binding = 5) uniform sampler2D drawn;
layout(set = 0, binding = 6) uniform sampler2D scene_depth;
// What the frame shows of the Character list and its ink lines (warp_carried.glsl).
layout(set = 0, binding = 7) uniform usampler2D carried;
// The world behind the Character list: the scene's colour before the list drew, with the sky.
layout(set = 0, binding = 9) uniform sampler2D world_behind;
// For each place of the near image: the motion of the Character list's place nearest it, times the
// share of the bloom there that is the list's, then that share (frame_generation_glow.comp).
layout(set = 0, binding = 11) uniform sampler2D glow_shares;
// The blocks where the Character list or an enemy may show, nonzero there (velocity.comp).
layout(set = 0, binding = 12, r32ui) uniform readonly uimage2D character_blocks;
// What each pixel of the picture holds of the Character list and its ink lines, where the frame
// is of another size than the picture (frame_generation_marks.comp).
layout(set = 0, binding = 13) uniform usampler2D marks;
// How the picture differs from the world behind the Character list around each cell
// (frame_generation_ground.comp): a difference for the nearer of that world and, half the image's
// width to the right, one for the farther, each with its distance in alpha (GroundScale and
// GroundPending).
layout(set = 0, binding = 15) uniform sampler2D ground;
// For each cell of 2 by 2 tiles with the Character list within its bloom's reach: the motion of
// the list that goes on to around it, and 1 in alpha (frame_generation_fronts.comp).
layout(set = 0, binding = 16) uniform sampler2D list_motions;
layout(set = 1, binding = 0) uniform sampler2D shown;
// The bloom the frame's tonemap added (tonemap.frag).
layout(set = 1, binding = 1) uniform sampler2D bloom;
// The motion blur's tiles: each one's fastest motion of the tiles around it, in pixels of the
// picture with y down (motion_blur_neighbor.comp), which the blur takes its taps along.
layout(set = 1, binding = 2) uniform sampler2D blur_tiles;
// What the Character list and the enemies change of the bloom: the bloom less the world's own
// without them (bloom_blur.frag), where list_bloom_kept tells that the bloom kept it apart.
layout(set = 1, binding = 3) uniform sampler2D list_bloom;

layout(push_constant) uniform Constants {
    // The share of the frame's motion the generated frame goes on by.
    float share;
    // Whether the Character list drew itself into the generated frame.
    uint characters;
    // The texels of the near image the frame's nearest surfaces take, and the frame's size: Dynamic
    // Resolution draws a frame smaller than the scene's images into their top left.
    ivec2 near_frame;
    ivec2 frame;
    // Whether the frame copied the world behind the Character list.
    uint behind_copied;
    // Whether the frame's bloom kept the list's change apart (list_bloom).
    uint list_bloom_kept;
    // The frame's grade and the meter's state, which tone the scene as the picture.
    Grade grade;
    Meter meter;
    // The darkest and the brightest colours of the picture the grade's Composite makes, a step of 8
    // bits wider.
    vec4 picture_lowest;
    vec4 picture_highest;
    // The frame's light, which holds the camera's motion.
    Light light;
    // The game's motion blur of the frame: its velocity scale (motion_blur.frag), 0 without the
    // blur, and whether it is motion blur Low's.
    float blur_scale;
    uint blur_low;
    // Whether the outlines marked their lines in carried, which takes fragment stores.
    uint inked;
    // Whether marks holds the frame's marks: carried has them for a frame of the picture's size.
    uint marked;
    // The first pixel of the target that shows the picture.
    ivec2 window_offset;
    // The window's contrast and saturation, 0 where the target is the generated picture.
    float contrast;
    float saturation;
};

// Whether the frame is smaller than the scene's images.
bool g_shrunk;

// A place across the frame in the near image, at most the frame's last texel centre there.
vec2 NearPlace(vec2 uv) {
    const vec2 texels = vec2(near_frame);
    return g_shrunk ? min(uv * texels, texels - 0.5) / vec2(textureSize(near, 0)) : uv;
}

ivec2 SceneTexel(vec2 uv) {
    return clamp(ivec2(uv * vec2(frame)), ivec2(0), frame - 1);
}

// Whether this frame shows the Character list at uv, which it does in none of the pixels of a
// block that holds none of it: carried tells of the others.
bool ShowsCharacter(vec2 uv) {
    const ivec2 at = SceneTexel(uv);
    return imageLoad(character_blocks, at / CharacterBlockPixels).r != 0u &&
           (texelFetch(carried, at, 0).r & CarriedList) != 0u;
}

// The pixels a gather at the corner between four pixels returns, from the corner's lower one.
const ivec2 Gathered[4] = ivec2[4](ivec2(0, 1), ivec2(1, 1), ivec2(1, 0), ivec2(0, 0));

// The copy of the world behind the Character list at uv: the scene's colour without the list,
// under the frame's fog and what the frame draws over the fog, and its distance from the eye.
vec4 CopiedBehindAt(vec2 uv) {
    const vec2 texels = vec2(frame);
    return textureLod(world_behind,
                      min(uv * texels, texels - 0.5) / vec2(textureSize(world_behind, 0)), 0.0);
}

// The clip motion of a place at uv that moves with the camera at distance_to_eye: its place in the
// last frame's clip space less its place in this frame's.
vec2 CameraMotion(vec2 uv, float distance_to_eye) {
    return CameraMotion(light.inverse_projection.xy, light.view_to_previous, ClipPlace(uv),
                        distance_to_eye);
}

// frame_generation_behind.comp's greatest distance.
const float FarthestDistance = 65000.0;

// The distance from the eye of a reversed depth of the scene's.
float DepthDistance(float depth) {
    const float distance_to_eye =
        1.0 / (light.inverse_projection.z * (1.0 - 2.0 * depth) + light.inverse_projection.w);
    return min(distance_to_eye, FarthestDistance);
}

// The distance from the eye of the world behind the Character list at uv: the copy's where this
// frame shows the list, and the scene's own elsewhere.
float BehindDistance(vec2 uv) {
    if (ShowsCharacter(uv)) {
        return CopiedBehindAt(uv).a;
    }
    return DepthDistance(texelFetch(scene_depth, SceneTexel(uv), 0).r);
}

// The world behind the Character list at uv, under the frame's fog.
vec3 BehindAt(vec2 uv) {
    return CopiedBehindAt(uv).rgb;
}

// The game's motion blur takes taps at -1, -0.5, 0.5 and 1 of a pixel's motion, at most 5 pixels
// (motion_blur.frag). These weigh the two outer and the two inner taps where they move as the pixel
// does. The pixel itself weighs 1 over its speed in pixels, at least 0.5.
const float BlurOuter = 1.805;
const float BlurInner = 3.0;

// Half the blur's reach at uv along its tile's motion, in texture coordinates, 0 where the frame
// does not blur the place, and in centre the weight of a pixel of clip_motion. Where the place's
// own motion is faster than its tile's, the taps go along it, as its tile will hold it too.
vec2 BlurStep(vec2 uv, vec2 clip_motion, out float centre) {
    const vec2 size = vec2(textureSize(picture, 0));
    const vec2 own = 0.5 * blur_scale * vec2(clip_motion.x, -clip_motion.y) * size;
    const float own_speed = length(own);
    centre = 1.0 / max(0.5, own_speed);
    const ivec2 tile_count = textureSize(blur_tiles, 0);
    vec2 pixels = texelFetch(blur_tiles, min(ivec2(uv * vec2(tile_count)), tile_count - 1), 0).xy;
    float speed = length(pixels);
    if (own_speed > speed) {
        pixels = own;
        speed = own_speed;
    }
    if (!(speed >= 1.0)) {
        return vec2(0.0);
    }
    return (blur_low != 0u ? 1.0 : 0.5) * (min(5.0, speed) / speed) * pixels / size;
}

// The world behind the Character list at uv as the frame's motion blur leaves it, by BlurStep's tap
// and centre. The game blurs twice by the 5 taps: together, 9 taps half a reach apart. Motion blur
// Low blurs once by 5 taps a reach apart.
vec3 BlurredBehindAt(vec2 uv, vec2 tap, float centre) {
    if (tap == vec2(0.0)) {
        return BehindAt(uv);
    }
    if (blur_low != 0u) {
        return (centre * BehindAt(uv) + BlurInner * (BehindAt(uv - tap) + BehindAt(uv + tap)) +
                BlurOuter * (BehindAt(uv - 2.0 * tap) + BehindAt(uv + 2.0 * tap))) /
               (centre + 2.0 * (BlurInner + BlurOuter));
    }
    // The 5 weights taken over themselves.
    const float weights[5] =
        float[5](centre * centre + 2.0 * (BlurInner * BlurInner + BlurOuter * BlurOuter),
                 2.0 * BlurInner * (centre + BlurOuter),
                 2.0 * BlurOuter * centre + BlurInner * BlurInner, 2.0 * BlurInner * BlurOuter,
                 BlurOuter * BlurOuter);
    vec3 sum = weights[0] * BehindAt(uv);
    [[dont_unroll]] for (int i = 1; i < 5; i++) {
        sum += weights[i] * (BehindAt(uv - float(i) * tap) + BehindAt(uv + float(i) * tap));
    }
    const float total = centre + 2.0 * (BlurInner + BlurOuter);
    return sum / (total * total);
}

// The tonemap's curve of the scene's colour c, before it adds the bloom (tonemap.frag).
vec3 Toned(vec3 c) {
    const vec3 x = max(c, vec3(0.0)) * meter.exposure;
    const vec3 curve = ((0.22 * x + 0.03) * x + 0.002) / ((0.22 * x + 0.3) * x + 0.06);
    return 2.3060 * curve - 0.07687;
}

// The bloom the tonemap adds at uv.
vec3 BloomAt(vec2 uv) {
    return grade.bloom_strength.w != 0.0 ? grade.bloom_strength.rgb * textureLod(bloom, uv, 0.0).rgb
                                         : vec3(0.0);
}

// The halvings of a segment of a channel's curve that find the value the curve makes a value of.
const int SegmentHalvings = 10;

// The value from 0 to 1 whose curve of channel is curved (composite.glsl's Curve): the segment
// between the knots around curved, then halvings of the segment.
float Uncurve(uint channel, float curved) {
    // Read straight from the grade: a copy in an array held 3 more registers all program long.
    int segment = 0;
    for (int i = 1; i < 6; i++) {
        if (grade.knots[channel][i] <= curved) {
            segment = i;
        }
    }
    const float p0 = grade.knots[channel][max(segment - 1, 0)];
    const float p1 = grade.knots[channel][segment];
    const float p2 = grade.knots[channel][segment + 1];
    const float p3 = grade.knots[channel][min(segment + 2, 6)];
    const float a = p0 - 2.5 * p1 + 2.0 * p2 - 0.5 * p3;
    const float b = 1.5 * (p1 - p2) + 0.5 * (p3 - p0);
    float low = 0.0;
    float high = 1.0;
    for (int i = 0; i < SegmentHalvings; i++) {
        const float x = 0.5 * (low + high);
        if (p1 + x * (0.5 * (p2 - p0) + x * (a + x * b)) < curved) {
            low = x;
        } else {
            high = x;
        }
    }
    return (float(segment) + 0.5 * (low + high)) / 6.0;
}

// The toned colour, from 0 to 1, that the game's Composite makes the picture's colour of: the
// inverse of composite.glsl's Composite.
vec3 Uncomposite(vec3 colour) {
    const vec3 curved = mix(pow((colour + 0.055) / 1.055, vec3(2.4)), colour / 12.92,
                            lessThan(colour, vec3(0.04045)));
    const vec3 saturated =
        vec3(Uncurve(0u, curved.r), Uncurve(1u, curved.g), Uncurve(2u, curved.b));
    const float y = dot(saturated, vec3(0.299, 0.587, 0.114));
    const float unsaturation = 1.0 / max(grade.saturation, 1e-3);
    const float cb = dot(saturated, vec3(-0.16874, -0.33126, 0.5)) * unsaturation;
    const float cr = dot(saturated, vec3(0.5, -0.41869, -0.08131)) * unsaturation;
    return clamp(y + vec3(1.402 * cr, -0.34414 * cb - 0.71414 * cr, 1.772 * cb), vec3(0.0),
                 vec3(1.0));
}

// Whether the game's Composite makes the picture's colour. The screen drawing before the HUD and
// the game's fade to black draw others.
bool Made(vec3 colour) {
    return all(greaterThanEqual(colour, picture_lowest.rgb)) &&
           all(lessThanEqual(colour, picture_highest.rgb));
}

// The pixel's own tile and its TileLists, which most of the places a pixel asks about share.
ivec2 g_tile = ivec2(-1);
vec3 g_tile_lists = vec3(0.0);

// Where the Character list's surfaces are around tile (frame_generation_tiles.comp): red is over 0
// where the 3 by 3 tiles hold one, blue where the 5 by 5 do, green has a bit for each of the 9.
vec3 TileLists(ivec2 tile) {
    return tile == g_tile ? g_tile_lists : texelFetch(tile_lists, tile, 0).rgb;
}

// Whether the tiles around tile hold the Character list.
bool TileList(ivec2 tile) {
    return TileLists(tile).r > 0.0;
}

// The tile of 8 by 8 texels of the near image that holds uv.
ivec2 TileAt(vec2 uv) {
    const ivec2 tile_count = (near_frame + 7) / 8;
    return min(ivec2(uv * vec2(near_frame)) / 8, tile_count - 1);
}

// What the passes after the Character list draw differs with the world's distance: the clouds lie
// before the sky and behind a building. A difference's scale is the base 2 logarithm of its
// distance from the eye, over 0 for every distance.
float GroundScale(float distance_to_eye) {
    return log2(clamp(distance_to_eye, 1.0 / 16.0, FarthestDistance)) + 5.0;
}
// A difference's alpha is its scale where the cell's own ground tells it, minus its scale where the
// cells around do, this much less again while it waits for them (SPREAD), and 0 for none.
const float GroundPending = 32.0;
// How much a difference at one scale tells of the ground at another: all at the same distance,
// a sixteenth at twice or half the distance, and of the sky next to nothing for a building.
float GroundAlike(float scale, float other) {
    const float apart = scale - other;
    const float alike = 1.0 / (1.0 + apart * apart);
    return alike * alike * alike * alike;
}
// The differences count in full where the most alike of them is at least a share of this.
const float GroundSure = 16.0;

// A cell of the ground takes this many tiles each way: what the passes after the list draw over a
// ground changes little from one tile to the next.
const int GroundTiles = 2;
const int GroundTexels = 8 * GroundTiles;

// The texel of ground that holds a cell's difference for the nearer of its world, with set 0,
// or the farther, with set 1.
ivec2 GroundTexel(ivec2 cell, int set) {
    return ivec2(cell.x + set * (textureSize(ground, 0).x / 2), cell.y);
}
