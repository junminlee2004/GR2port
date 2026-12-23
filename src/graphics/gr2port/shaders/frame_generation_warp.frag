// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_control_flow_attributes : require

#include "contrast_saturation.glsl"
#include "warp.glsl"
#include "warp_edge.glsl"
#include "window_turn.glsl"

// Motion Warp: the frame share of a frame after the game's. For each pixel it finds the place that
// moves there, iterated from the motion at it (Bowles et al., "Iterative Image Warping", 2012):
// once from the pixel's own motion and once from that of the nearest surface that goes on to its
// tile (frame_generation_fronts.comp). It keeps the nearer of the places that settle. Where none
// does, a moving surface uncovers the pixel, which takes the farther of the last two places. The
// HUD, where the frame's picture differs from the one without it, shows unmoved.
// With characters set, the Character list drew itself into the generated frame (character.vert and
// character_depth.frag with CHARACTER_WARP), with alpha 1 where this frame shows the surface. Those
// pixels stay, unless the warp finds a nearer surface of the scene's. The list's ink lines go on
// with the list. Where the world's place holds the list or a line, the pixel shows the world behind
// the list (FrameGeneration::CopyBehind), toned to match the picture of the ground around it.
// WORLD is the warp's first draw, a small program for the pixels that show the world alone or a
// drawn character: it drops the others, which the whole program then draws (DrawWarp).
layout(location = 0) out vec4 generated;

// Shows colour in the generated frame's pixel.
void Show(vec4 colour) {
    generated = vec4(ContrastSaturation(colour.rgb, contrast, saturation), 1.0);
}

#include "composite.glsl"

const int Steps = 3;
// The least difference of a colour channel that is the HUD's.
const float HudDifference = 0.5 / 255.0;
// The scene is in front of a drawn character where its depth is over this times the character's.
const float InFront = 1.01;

// Two places less than this part of a pixel apart show one picture.
const float SamePlace = 0.125;

// The way a pixel goes on until the generated frame shows, in texture coordinates, from its clip
// motion: its place in the last frame's clip space less its place in this frame's, y up.
vec2 MotionAheadOf(vec2 clip_motion) {
    return 0.5 * share * vec2(-clip_motion.x, clip_motion.y);
}

// The way a place at uv with clip_motion goes on, as the frame's edges let it.
vec2 AheadAt(vec2 uv, vec2 clip_motion) {
    return AheadFromEdge(MotionAheadOf(clip_motion), uv, 1.0 - uv);
}

// The motion ahead of the scene's pixel at uv.
vec2 MotionAhead(vec2 uv) {
    return AheadAt(uv, textureLod(near, NearPlace(uv), 0.0).xy);
}

// The next step from before, a place with clip_motion, to the place that goes on to uv. Within
// EdgeReach of the edge its motion comes from, a place goes on by half its distance from the edge
// (warp_edge.glsl), so a full step overshoots by half: two thirds of it meet the place at once.
vec2 PlaceFrom(vec2 uv, vec2 before, vec2 clip_motion) {
    const vec2 ahead = MotionAheadOf(clip_motion);
    const vec2 from_edge = mix(before, 1.0 - before, lessThan(ahead, vec2(0.0)));
    const vec2 at = uv - AheadFromEdge(ahead, before, 1.0 - before);
    return mix(at, (2.0 * at + before) / 3.0, lessThan(from_edge, EdgeReach * abs(ahead)));
}

struct Place {
    vec2 at;
    vec2 before;
    bool settled;
    // The depth of the nearest surface at the last place the search read, and how much of the
    // motion there is the Character list's.
    float depth;
    float list;
};

// The place in this frame that is at uv when the generated frame shows, iterated from first, a
// place one step in. It settled when one more step moves it less than half a texel, which ends the
// search: most places settle at the first step.
Place Find(vec2 uv, vec2 first, vec2 texel) {
    vec2 at = first;
    vec2 before = first;
    vec4 surface;
    for (int i = 1; i < Steps; i++) {
        before = at;
        surface = textureLod(near, NearPlace(before), 0.0);
        at = PlaceFrom(uv, before, surface.xy);
        if (all(lessThanEqual(abs(at - before), 0.5 * texel))) {
            return Place(at, before, true, surface.z, surface.w);
        }
    }
    surface = textureLod(near, NearPlace(at), 0.0);
    const vec2 next = PlaceFrom(uv, at, surface.xy);
    return Place(at, before, all(lessThanEqual(abs(next - at), 0.5 * texel)), surface.z,
                 surface.w);
}

// The farther of the last two places of a search that did not settle, by reversed depth. list is
// how much of the motion at either is the Character list's, and list_motion the motion there.
vec2 Farther(Place place, out float list, out vec2 list_motion) {
    const vec4 a = textureLod(near, NearPlace(place.at), 0.0);
    const vec4 b = textureLod(near, NearPlace(place.before), 0.0);
    list = max(a.w, b.w);
    list_motion = a.w >= b.w ? a.xy : b.xy;
    return a.z <= b.z ? place.at : place.before;
}

// The place of the world behind the Character list that goes on to uv with the camera, at that
// world's own distance: iterated from uv as Find does, or the farther of the last two places where
// none settles. clip_motion is the world's motion there.
vec2 BehindPlace(vec2 uv, vec2 texel, out vec2 clip_motion) {
    vec2 hidden = uv;
    vec2 before = uv;
    for (int i = 0; i < 2; i++) {
        before = hidden;
        clip_motion = CameraMotion(before, BehindDistance(before));
        hidden = PlaceFrom(uv, before, clip_motion);
    }
    if (any(greaterThan(abs(hidden - before), 0.5 * texel)) &&
        BehindDistance(before) > BehindDistance(hidden)) {
        hidden = before;
    }
    return hidden;
}

// The reach in pixels of the frame's motion blur at uv, 0 where its tile moves less than a pixel. A
// place whose reach falls short of the pixel's by over BlurSharper is too sharp to show there.
float BlurReach(vec2 uv) {
    const ivec2 tile_count = textureSize(blur_tiles, 0);
    const float speed =
        length(texelFetch(blur_tiles, min(ivec2(uv * vec2(tile_count)), tile_count - 1), 0).xy);
    return speed >= 1.0 ? min(5.0, speed) : 0.0;
}
const float BlurSharper = 1.0;

#ifdef WORLD
// The bloom's strength, which main reads ahead of every branch: the driver loads it there once for
// the draw, and after a branch once a pixel.
vec4 g_bloom_strength;
#define BLOOM_STRENGTH g_bloom_strength
#else
#define BLOOM_STRENGTH grade.bloom_strength
#endif

// What the Character list changes of the bloom the tonemap adds at uv, which goes on with the
// list: its own light, less the light of the world it hides. Zero without it kept apart.
vec3 ListBloomAt(vec2 uv) {
    return list_bloom_kept != 0u && BLOOM_STRENGTH.w != 0.0
               ? BLOOM_STRENGTH.rgb * textureLod(list_bloom, uv, 0.0).rgb
               : vec3(0.0);
}

// The picture's colour of the toned colour t.
vec3 Picture(vec3 t) {
    return Composite(clamp(t, vec3(0.0), vec3(1.0)));
}

// The marks of pixels of the picture (warp_carried.glsl) from what carried tells of the frame's
// pixels they are, in a frame of the picture's size.
uvec4 MarksOf(uvec4 held) {
    const uvec4 lists = uvec4(notEqual(held & uvec4(CarriedList), uvec4(0u)));
    const uvec4 inks = uvec4(notEqual(held & uvec4(CarriedInk), uvec4(0u)));
    return max(lists, inks) * MarkGoes |
           uvec4(notEqual(held & uvec4(CarriedHeld), uvec4(0u))) * MarkHeld | lists * MarkAllList |
           inks * MarkInked |
           uvec4(notEqual(held & uvec4(CarriedBlurred), uvec4(0u))) * MarkBlurred;
}

// The four pixels of the picture around a place, from base, in Gathered's order: their shares, how
// much of each goes on with the Character list, and whether it is clear of the list, its lines and
// their blur. inked: any holds a line's ink. all_list: each is all the list's own.
struct Pixels {
    ivec2 base;
    vec4 shares;
    vec4 goes;
    bvec4 clear;
    bool inked;
    bool all_list;
};

// The pixels of the picture around at, and whether any holds something of the Character list, its
// lines or their blur. The picture's pixels tell it, not the frame's: a smaller frame spreads a
// line into the picture's pixels beside it.
bool PixelsAt(vec2 at, out Pixels pixels) {
    const ivec2 size = textureSize(picture, 0);
    const vec2 place = at * vec2(size) - 0.5;
    pixels.base = clamp(ivec2(floor(place)), ivec2(0), size - 2);
    const uvec4 held =
        marked != 0u
            ? textureGather(marks, vec2(pixels.base + 1) / vec2(size), 0)
            : MarksOf(textureGather(
                  carried, vec2(pixels.base + 1) / vec2(textureSize(carried, 0)), 0));
    pixels.clear = equal(held & uvec4(MarkHeld | MarkBlurred), uvec4(0u));
    if (all(pixels.clear)) {
        return false;
    }
    const vec2 f = clamp(place - vec2(pixels.base), vec2(0.0), vec2(1.0));
    pixels.shares =
        vec4((1.0 - f.x) * f.y, f.x * f.y, f.x * (1.0 - f.y), (1.0 - f.x) * (1.0 - f.y));
    pixels.goes = vec4(held & uvec4(MarkGoes)) / float(MarkGoes);
    pixels.inked = any(notEqual(held & uvec4(MarkInked), uvec4(0u)));
    pixels.all_list = all(notEqual(held & uvec4(MarkAllList), uvec4(0u)));
    return true;
}

// How the picture differs from the world behind the Character list at distance_to_eye around uv:
// the differences of the four cells around, by bilinear weight and by how alike their distances
// are, or 0 where none is alike.
vec3 GroundDifference(vec2 uv, float distance_to_eye) {
    const ivec2 cell_count = (near_frame + GroundTexels - 1) / GroundTexels;
    const vec2 place = uv * vec2(near_frame) / float(GroundTexels) - 0.5;
    const ivec2 base = ivec2(floor(place));
    const vec2 part = place - vec2(base);
    const float scale = GroundScale(distance_to_eye);
    vec3 sum = vec3(0.0);
    float total = 0.0;
    float most = 0.0;
    for (int i = 0; i < 4; i++) {
        const ivec2 offset = ivec2(i & 1, i >> 1);
        const ivec2 cell = clamp(base + offset, ivec2(0), cell_count - 1);
        const vec2 shares = mix(1.0 - part, part, vec2(offset));
        for (int set = 0; set < 2; set++) {
            const vec4 here = texelFetch(ground, GroundTexel(cell, set), 0);
            if (here.a == 0.0 || here.a < -GroundPending) {
                continue;
            }
            const float alike = GroundAlike(scale, abs(here.a));
            const float weight = shares.x * shares.y * alike;
            sum += weight * here.rgb;
            total += weight;
            most = max(most, alike);
        }
    }
    return total > 0.0 ? min(1.0, GroundSure * most) * sum / total : vec3(0.0);
}

// The world behind the Character list at hidden, toned, with the bloom glow: blurred as the frame
// blurs shown_at, the generated frame's pixel, with clip_motion the world's motion at hidden.
// GroundDifference adds what the passes after the list draw there, as the clouds before the sky.
vec3 BehindToned(vec2 hidden, vec3 glow, vec2 clip_motion, vec2 shown_at) {
    float centre = 1.0;
    const vec2 tap = blur_scale != 0.0 ? BlurStep(shown_at, clip_motion, centre) : vec2(0.0);
    // Added after the blur: held through the blur's taps, it cost registers.
    const vec3 toned = Toned(BlurredBehindAt(hidden, tap, centre)) + glow;
    return toned + GroundDifference(hidden, BehindDistance(hidden));
}

// How much of the bloom at uv is the Character list's, in z, and the motion of the list's place
// nearest it, in xy (frame_generation_glow.comp): 0 where no tile of the texels around uv is around
// the list.
vec3 GlowAt(vec2 uv) {
    const vec2 place = NearPlace(uv);
    const ivec2 last = near_frame - 1;
    const ivec2 first =
        clamp(ivec2(floor(place * vec2(textureSize(near, 0)) - 0.5)), ivec2(0), last);
    const ivec2 low = first / 8;
    const ivec2 high = min(first + 1, last) / 8;
    const vec3 lists = TileLists(low);
    if (lists.b == 0.0) {
        return vec3(0.0);
    }
    bool around = lists.r > 0.0;
    if (high.x != low.x) {
        around = around || TileList(ivec2(high.x, low.y));
    }
    if (high.y != low.y) {
        around = around || TileList(ivec2(low.x, high.y));
    }
    if (high != low) {
        around = around || TileList(high);
    }
    if (!around) {
        return vec3(0.0);
    }
    const vec4 glow = textureLod(glow_shares, place, 0.0);
    return vec3(glow.z > 0.0 ? glow.xy / glow.z : vec2(0.0), glow.z);
}

// The bloom that moves less than Uncurve tells two toned colours apart by: half a step of its
// halvings of a segment, of the 6 a curve has.
const float GlowStep = 0.5 / (6.0 * float(1 << SegmentHalvings));

// The motion of the Character list that goes on to around uv, which its bloom goes on by
// (frame_generation_fronts.comp).
vec2 ListMotionAt(vec2 uv) {
    const vec2 cells = vec2(near_frame) / 16.0;
    const vec4 motion = textureLod(list_motions,
                                   min(uv * cells, ceil(cells) - 0.5) /
                                       vec2(textureSize(list_motions, 0)),
                                   0.0);
    return motion.a > 0.0 ? motion.xy / motion.a : vec2(0.0);
}

// colour, the picture's at at, toned, with the Character list's change of the bloom moved on: the
// change at list_from, the place the list's motion brings to the pixel, replaces the one at at.
// from_around and to_around tell whether the list's bloom reaches at and the pixel. False where
// that moves nothing, or the Composite did not make colour.
bool MovedToned(vec2 at, vec3 colour, vec2 list_from, bool from_around, bool to_around,
                out vec3 toned) {
    toned = vec3(0.0);
    if (!(from_around || to_around) || !Made(colour)) {
        return false;
    }
    const vec3 moved = (to_around ? ListBloomAt(list_from) : vec3(0.0)) -
                       (from_around ? ListBloomAt(at) : vec3(0.0));
    // Less than Uncurve tells apart changes nothing of the picture's colour.
    if (all(lessThan(abs(moved), vec3(GlowStep)))) {
        return false;
    }
    toned = Uncomposite(colour) + moved;
    return true;
}

// The place that the Character list's motion brings to uv, found as Find does from guess, a motion
// of the list near uv, with how much of the bloom there is the list's (GlowAt). A place with none
// of the list near ends the search. False where none settles, as between two characters that pass.
bool ListPlace(vec2 uv, vec2 guess, vec2 texel, out vec2 place, out float list_share) {
    place = uv - AheadAt(uv, guess);
    for (int i = 0; i < Steps; i++) {
        const vec3 glow = GlowAt(place);
        list_share = glow.z;
        if (glow.z == 0.0) {
            return true;
        }
        const vec2 next = PlaceFrom(uv, place, glow.xy);
        const bool settled = all(lessThanEqual(abs(next - place), 0.5 * texel));
        place = next;
        if (settled) {
            return true;
        }
    }
    return false;
}

void main() {
#ifdef WORLD
    g_bloom_strength = grade.bloom_strength;
#endif
    const ivec2 size = textureSize(picture, 0);
    const ivec2 pixel = UprightPixel(ivec2(gl_FragCoord.xy) - window_offset, size);
    g_shrunk = any(lessThan(frame, textureSize(scene_depth, 0)));
    const vec4 final_colour = texelFetch(shown, pixel, 0);
    if (any(greaterThan(abs(final_colour.rgb - texelFetch(picture, pixel, 0).rgb),
                        vec3(HudDifference)))) {
        Show(final_colour);
        return;
    }
    const float drawn_depth = characters != 0u ? texelFetch(drawn, pixel, 0).r : 0.0;
    const vec2 uv = (vec2(pixel) + 0.5) / vec2(size);
    const vec2 texel = 1.0 / vec2(near_frame);
    // The nearest surface that goes on to the tiles around the pixel's, with a depth under 0 for
    // none, and in alpha whether the list's bloom reaches the tile (frame_generation_fronts.comp).
    const ivec2 tile = TileAt(uv);
    const vec4 front_around = texelFetch(tiles, tile, 0);
    const vec3 front = front_around.xyz;
    // Whether the bloom kept the list's change apart, and whether it reaches the pixel's tile.
    const bool blooms = list_bloom_kept != 0u && BLOOM_STRENGTH.w != 0.0;
    const bool to_around = blooms && front_around.a > 0.0;
    g_tile = tile;
    g_tile_lists = texelFetch(tile_lists, tile, 0).rgb;
    const vec2 own_ahead = MotionAhead(uv);
    const vec2 front_ahead = AheadAt(uv, front.xy);
    const Place own = Find(uv, uv - own_ahead, texel);
    // A surface no nearer than the one the pixel's own motion settles on does not show before it.
    const bool tried_front = front.z >= 0.0 && !(own.settled && front.z <= own.depth) &&
                             any(greaterThan(abs(front_ahead - own_ahead), 0.5 * texel));
    Place ahead = own;
    vec2 at = own.at;
    float list = own.list;
    vec2 list_motion = vec2(0.0);
    bool uncovered = false;
    if (tried_front) {
        ahead = Find(uv, uv - front_ahead, texel);
        // Both may settle on one surface, a part of a texel apart: the pixel's own place stands.
        if (ahead.settled && (!own.settled || (ahead.depth > own.depth &&
                                               any(greaterThan(abs(ahead.at - own.at), texel))))) {
            at = ahead.at;
            list = ahead.list;
        } else if (!own.settled) {
            at = Farther(own, list, list_motion);
            uncovered = true;
        }
    } else if (!own.settled) {
        at = Farther(own, list, list_motion);
        uncovered = true;
    }
    // A character that drew itself here shows.
    if (drawn_depth > 0.0) {
        const vec4 character = imageLoad(characters_drawn, pixel);
        if (character.a > 0.5 &&
            (ShowsCharacter(at) ||
             texelFetch(scene_depth, SceneTexel(at), 0).r <= InFront * drawn_depth)) {
            Show(character);
            return;
        }
#ifndef WORLD
        // The frame holds no pixels of a surface that another part of the list hides in it: the
        // picture at the place found stands for them. A surface behind the world draws nothing, and
        // the pixel shows what it would without it.
        if (character.a <= 0.5 && DepthDistance(drawn_depth) <= InFront * BehindDistance(at)) {
            Show(textureLod(picture, at, 0.0));
            return;
        }
#endif
    }
#ifdef WORLD
    // The world alone shows here: no character drew, neither the pixel nor its place has the list,
    // its bloom or its blur near, and the list's bloom moves by less than Uncurve tells apart.
    bool alone = characters == 0u;
    if (!alone && drawn_depth <= 0.0 && list <= 0.0 &&
        (g_tile_lists.b <= 0.0 || GlowAt(uv).z <= 0.0)) {
        const ivec2 world_tile = TileAt(at);
        const vec3 world_lists = TileLists(world_tile);
        if ((blur_scale == 0.0 || world_lists.r <= 0.0) &&
            (world_lists.b <= 0.0 || GlowAt(at).z <= 0.0)) {
            const bool from_around =
                blooms &&
                (world_tile == tile ? front_around.a : texelFetch(tiles, world_tile, 0).a) > 0.0;
            vec3 moved = vec3(0.0);
            if (to_around) {
                moved = ListBloomAt(uv - AheadAt(uv, ListMotionAt(uv)));
            }
            if (from_around) {
                moved -= ListBloomAt(at);
            }
            alone = all(lessThan(abs(moved), vec3(GlowStep)));
        }
    }
    if (!alone) {
        discard;
    }
    Show(textureLod(picture, at, 0.0));
#else
    if (characters == 0u) {
        Show(textureLod(picture, at, 0.0));
        return;
    }
    // The list drew itself where it shows. What else moves here with it is the picture's share of
    // its ink lines, and of the list's edge beside them, at the place the list's motion comes from.
    // GlowAt gives 0 where no tile within two of the pixel's holds the list.
    const vec3 to_glow = g_tile_lists.b > 0.0 ? GlowAt(uv) : vec3(0.0);
    bool with_list = list > 0.0;
    vec2 list_at = at;
    // A search that settled on the list is at the list's place, with the list all around it.
    float list_near = 1.0;
    if (uncovered || !with_list) {
        with_list = (with_list || to_glow.z > 0.0) &&
                    ListPlace(uv, with_list ? list_motion : to_glow.xy, texel, list_at, list_near);
    }
    if (inked == 0u) {
        // Without the lines marked, what the list's motion found moves with the list.
        if (list > 0.0 && !uncovered && !ShowsCharacter(at)) {
            const vec4 colour = textureLod(picture, at, 0.0);
            Show(colour);
            return;
        }
        with_list = false;
    }
    // The rest is the world: at the place found, or, where the list's motion found that, at the
    // place that comes here with the camera at the world's own distance.
    vec2 world_at = at;
    vec2 clip_motion = vec2(0.0);
    const bool camera = list > 0.0 && behind_copied != 0u;
    if (camera) {
        world_at = BehindPlace(uv, texel, clip_motion);
    }
    // Where the list and the world come from one place, the picture there is all of the pixel.
    if (with_list && all(lessThan(abs(list_at - world_at) * vec2(frame), vec2(SamePlace)))) {
        Show(textureLod(picture, list_at, 0.0));
        return;
    }
    Pixels pixels;
    vec3 carried_colour = vec3(0.0);
    float carried_share = 0.0;
    if (with_list && list_near > 0.0 && PixelsAt(list_at, pixels)) {
        // Where the picture shows nothing but the list, the list's own drawing left nothing out.
        if (pixels.inked || !pixels.all_list) {
            carried_share = dot(pixels.shares, pixels.goes);
            if (carried_share > AllCarried) {
                Show(textureLod(picture, list_at, 0.0));
                return;
            }
        }
        for (int i = 0; i < 4; i++) {
            const float goes = carried_share > 0.0 ? pixels.shares[i] * pixels.goes[i] : 0.0;
            if (goes > 0.0) {
                carried_colour += goes * texelFetch(picture, pixels.base + Gathered[i], 0).rgb;
            }
        }
    }
    // The list, its lines and their blur are no part of the world. Between pixels of the picture
    // that hold any and clear ones, the world is as the clear ones show it. Where every pixel holds
    // some, the world behind the list shows, toned as the picture, with the list's bloom moved on.
    const vec4 picture_colour = textureLod(picture, world_at, 0.0);
    // Where the list's surfaces are around the world's place, which most pixels have none near.
    const ivec2 world_tile = TileAt(world_at);
    const vec3 world_lists = TileLists(world_tile);
    const vec3 from_glow = world_lists.b > 0.0 ? GlowAt(world_at) : vec3(0.0);
    const bool world_tiles = world_lists.r > 0.0;
    vec3 world = picture_colour.rgb;
    bool hidden = false;
    // The blur spreads the list farther than its bloom's share reaches.
    if ((from_glow.z > 0.0 || (blur_scale != 0.0 && world_tiles)) &&
        behind_copied != 0u && Made(picture_colour.rgb) && PixelsAt(world_at, pixels)) {
        float clear_share = 0.0;
        vec3 clear = vec3(0.0);
        for (int i = 0; i < 4; i++) {
            if (pixels.clear[i] && pixels.shares[i] > 0.0) {
                clear_share += pixels.shares[i];
                clear += pixels.shares[i] * texelFetch(picture, pixels.base + Gathered[i], 0).rgb;
            }
        }
        hidden = clear_share == 0.0;
        if (!hidden) {
            world = clear / clear_share;
        }
    }
    // The frame's blur leaves the ground sharp in the tiles a still character fills. Where the
    // pixel's own tile blurs more, the world behind the list shows, spread as that tile does.
    if (!hidden && blur_scale != 0.0 && behind_copied != 0u && world_tiles &&
        Made(picture_colour.rgb) && BlurReach(world_at) + BlurSharper < BlurReach(uv)) {
        hidden = true;
    }
    // The list's change of the bloom goes on by the motion of the list around the pixel, not of the
    // hair nearest it, which sways on its own: the bloom spreads the light of all of a character.
    const bool from_around =
        blooms && (world_tile == tile ? front_around.a : texelFetch(tiles, world_tile, 0).a) > 0.0;
    const vec2 list_from = to_around ? uv - AheadAt(uv, ListMotionAt(uv)) : uv;
    // Both ways end in one Picture: one each put the Composite in the program twice.
    vec3 toned;
    bool recoloured = true;
    if (hidden) {
        if (!camera) {
            clip_motion = textureLod(near, NearPlace(world_at), 0.0).xy;
        }
        // The bloom of the world's place without the list's change, and the change at the place the
        // list's motion brings here.
        vec3 glow = BloomAt(world_at);
        if (from_around) {
            glow -= ListBloomAt(world_at);
        }
        if (to_around) {
            glow += ListBloomAt(list_from);
        }
        toned = BehindToned(world_at, glow, clip_motion, uv);
    } else {
        recoloured = MovedToned(world_at, world, list_from, from_around, to_around, toned);
    }
    if (recoloured) {
        world = Picture(toned);
    }
    Show(vec4(carried_colour + (1.0 - carried_share) * world, picture_colour.a));
#endif
}
