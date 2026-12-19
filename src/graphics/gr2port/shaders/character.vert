// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#version 460
#extension GL_GOOGLE_include_directive : require

// MergedDraws draws each list in merged runs whose records share a window of 65536. A run's
// indices hold their draw's record less the window's first, its base instance, in the upper 16 bits
// and the vertex in the lower.
#define VERTEX_INDEX (uint(gl_VertexIndex) & 0xffffu)
#define DRAW_RECORD (uint(gl_BaseInstance) + (uint(gl_VertexIndex) >> 16))
#include "scene.glsl"
#include "vertex.glsl"
#ifdef CHARACTER_WARP
#include "warp_edge.glsl"
#endif

#ifdef CHARACTER_MOTION
// A Character list vertex's place in the clip history: x, y and w of its clip position, and its
// motion on the screen over the step to it in two halves (ScreenMotion), or UnknownMotion.
struct ClipEntry {
    vec3 clip;
    uint motion;
};
layout(buffer_reference, std430, buffer_reference_align = 16) buffer ClipHistory {
    ClipEntry entries[];
};
const uint UnknownMotion = 0xffffffffu;
#endif

layout(push_constant) uniform Constants {
    Draws scene_draws;
    Characters scene_characters;
    Decals scene_decals;
    Light light;
    vec2 target_inverse;
#ifdef CHARACTER_MOTION
    // The frame's clip history, and the last frame's, which holds that frame's positions when
    // last_clip_mode is LastClipKept.
    layout(offset = 60) uint last_clip_mode;
    layout(offset = 64) ClipHistory clip_history;
    layout(offset = 72) ClipHistory last_clip_history;
#endif
    // The records the packet's character table has room for.
    layout(offset = 80) uint character_room;
#ifdef CHARACTER_WARP
    // Motion Warp's characters: the share of their motion since the last frame they go on by.
    layout(offset = 84) float share;
#endif
};

layout(location = 0) out vec3 view_position;
// The normal, and in w the rim's share of the bend.
layout(location = 1) out vec4 normal;
// The tangent, and in w the sign of the bitangent.
layout(location = 2) out vec4 tangent;
layout(location = 3) out vec2 texcoord;
layout(location = 4) out vec2 decal_texcoord;
layout(location = 5) out vec2 model_xy;
layout(location = 6) out vec4 vertex_color;
layout(location = 7) flat out uint draw_index;
// The draw's material, texture, decal and vertex colour element, which the pixel program would
// otherwise wait for its record to load.
layout(location = 10) flat out uvec4 draw_words;
#ifdef CHARACTER_MOTION
// The clip position's x, y and w, and the last frame's.
layout(location = 8) out vec3 current_clip;
layout(location = 9) out vec3 last_clip;
#ifndef CHARACTER_WARP
// How much of the vertex's motion Motion Warp carries on (Steadiness).
layout(location = 11) out float steadiness;
#endif
#endif

// Where a model position falls on a decal, and in z its squared distance from the decal's position.
// The decal faces its target direction with its right side horizontal.
vec3 OnDecal(vec3 model, vec3 position, vec3 target, vec2 scale) {
    const vec3 direction = normalize(target);
    const vec3 right = normalize(vec3(direction.z, 0.0, -direction.x));
    const vec3 up = normalize(cross(direction, right));
    const vec3 offset = model - position;
    return vec3(scale.x * dot(offset, right) + 0.5, 0.5 - scale.y * dot(offset, up),
                dot(offset, offset));
}

// The nearest decal's coordinates, from the unskinned position.
vec2 DecalTexcoord(vec3 model, uint index) {
    vec3 nearest = OnDecal(model, scene_decals.decals[index].positions[0].xyz,
                           scene_decals.decals[index].targets[0].xyz,
                           scene_decals.decals[index].scales[0]);
    for (uint i = 1u; i < 3u; i++) {
        const vec3 other = OnDecal(model, scene_decals.decals[index].positions[i].xyz,
                                   scene_decals.decals[index].targets[i].xyz,
                                   scene_decals.decals[index].scales[i]);
        if (nearest.z >= other.z) {
            nearest = other;
        }
    }
    return nearest.xy;
}

#ifdef CHARACTER_MOTION
// Where the last frame's clip positions are found (renderer.cpp): in its clip history, else where
// the camera alone moved them, or where they are.
const uint LastClipCamera = 0u;
const uint LastClipKept = 1u;
const uint LastClipHeld = 2u;

// The motion the last frame's history keeps with the vertex's place, UnknownMotion for none, and
// whether the draw found its place in the last frame at all (KeepClip).
uint last_motion = UnknownMotion;
bool last_known = false;

// The vertex's motion on the screen, from last, its clip position in the last frame, to now, its
// clip position in this one; false where either is behind the camera or the motion is past
// MaxMotion.
bool ScreenMotion(vec3 last, vec3 now, out vec2 motion) {
    motion = now.xy / now.z - last.xy / last.z;
    return last.z > 0.0 && now.z > 0.0 && all(lessThan(abs(motion), vec2(MaxMotion)));
}

// Finds the last frame's clip position, and keeps the vertex's in the frame's clip history with its
// motion on the screen since then: the last frame's is in that frame's history, where the last
// frame's matrix and palette of the shape the draw took over from put its unskinned position
// (ClipSwap), or else where the view position was under the last frame's camera, or with
// LastClipHeld where it is. The last two measure no motion.
void KeepClip(vec4 clip, vec3 view, uint character, vec3 unskinned, Address skin,
              Address palette, uint bones) {
    const uint vertex = VERTEX_INDEX;
    current_clip = clip.xyw;
    const uint last = scene_characters.characters[character].last_clip_history;
    bool measured = true;
    if (last_clip_mode == LastClipKept && last != NoClipHistory && (last & ClipSwap) != 0u) {
        const Address swapped = AddressAt(palette, last & ~ClipSwap, 16u);
        Rows rows = Rows(swapped);
        const mat4 last_matrix = mat4(rows.rows[0], rows.rows[1], rows.rows[2], rows.rows[3]);
        const vec3 last_model = SkinPosition(unskinned, skin, AddressAt(swapped, 64u), bones);
        last_clip = (last_matrix * vec4(last_model, 1.0)).xyw;
    } else if (last_clip_mode == LastClipKept && last != NoClipHistory) {
        const ClipEntry entry = last_clip_history.entries[last + vertex];
        last_clip = entry.clip;
        last_motion = entry.motion;
    } else if (last_clip_mode == LastClipHeld) {
        last_clip = clip.xyw;
        measured = false;
    } else {
        last_clip = (light.view_to_previous * vec4(view, 1.0)).xyw;
        measured = false;
    }
    last_known = measured;
#ifndef CHARACTER_WARP
    const uint history = scene_characters.characters[character].clip_history;
    if (history != NoClipHistory) {
        vec2 motion;
        measured = measured && ScreenMotion(last_clip, clip.xyw, motion);
        clip_history.entries[history + vertex] =
            ClipEntry(clip.xyw, measured ? packHalf2x16(motion) : UnknownMotion);
    }
#endif
}

// A change of motion that carried on by half a frame moves a place less than about 3 pixels of a
// 1080-line screen, in normalized device coordinates (renderer.cpp's UnseenChange).
const float UnseenChange = 0.0125;

// How much of the vertex's motion since the last frame Motion Warp carries on, 0 to 1: as much as
// it matches the vertex's motion on the screen over the step before. A kick's limbs start, stop and
// turn from one frame to the next, and a jump throws the whole body up at once; such a motion
// carried on put the body where it never is, so it stays where the frame shows it. The motion on
// the screen counts, the camera's and the body's together: a camera that follows Kat cancels much
// of her motion, and the two parts carried on by different shares parted her body from itself. A
// change too small to see carried on counts as none. Without the step before, the motion goes on
// whole. A draw that did not find itself in the last frame, as when the game changes a character's
// model, has no motion measured at all: where the camera alone would have moved it is no guide
// while the camera follows it, and carried on it threw the body across the screen, so it stays
// where the frame shows it. The motion pass keeps this with the pixel's motion
// (character_depth.frag), so that Motion Warp moves what is drawn over a character, as her outline
// and her glass, as far as it moves her.
float Steadiness() {
    if (!last_known) {
        return 0.0;
    }
    vec2 motion;
    if (last_motion == UnknownMotion || !ScreenMotion(last_clip, current_clip, motion)) {
        return 1.0;
    }
    const float size = length(motion);
    const float change = max(length(motion - unpackHalf2x16(last_motion)) - UnseenChange, 0.0);
    return size > 0.0 ? clamp(1.0 - change / size, 0.0, 1.0) : 1.0;
}
#endif

#ifdef CHARACTER_WARP
// The most by which the depth row of a draw's matrix may differ from a multiple of its w row, as a
// share of the w row's length, for the clip depth to follow from w alone.
const float DepthFromW = 1e-4;

// Motion Warp's vertex from the clip histories alone, without its bones: the frame's motion pass
// kept the vertex's clip position there (KeepClip), and the last frame's kept its own. The clip
// depth, which the histories do not hold, follows from w where the depth row of the draw's matrix
// is a multiple of its w row but for the constant, as a perspective's is. False where a history
// lacks the vertex or the matrix is of another kind: main then finds the vertex as the motion
// pass did.
bool WarpFromHistory() {
    Draws draws = scene_draws;
    const uint character = draws.draws[DRAW_RECORD].material - 1u;
    const uint history = scene_characters.characters[character].clip_history;
    const uint last = scene_characters.characters[character].last_clip_history;
    if (last_clip_mode != LastClipKept || history == NoClipHistory || last == NoClipHistory ||
        (last & ClipSwap) != 0u) {
        return false;
    }
    const mat4 matrix = draws.draws[DRAW_RECORD].world_view_projection;
    const vec3 depth_row = vec3(matrix[0].z, matrix[1].z, matrix[2].z);
    const vec3 w_row = vec3(matrix[0].w, matrix[1].w, matrix[2].w);
    const float w_length2 = dot(w_row, w_row);
    const float scale = dot(depth_row, w_row) / w_length2;
    if (!all(lessThanEqual(abs(depth_row - scale * w_row),
                           vec3(DepthFromW * sqrt(w_length2))))) {
        return false;
    }
    const uint vertex = VERTEX_INDEX;
    const vec3 now = clip_history.entries[history + vertex].clip;
    const ClipEntry entry = last_clip_history.entries[last + vertex];
    current_clip = now;
    last_clip = entry.clip;
    last_motion = entry.motion;
    last_known = true;
    // OpenGL depth, -w near to w far, to reverse depth, 1 near to 0 far.
    const float depth =
        0.5 * (now.z - (scale * now.z + matrix[3].z - scale * matrix[3].w));
    gl_Position = vec4(now.xy, depth, now.z);
    if (last_clip.z > 0.0) {
        const vec3 moved = ClipFromEdge(now, now + share * Steadiness() * (now - last_clip));
        gl_Position = vec4(moved.xy, depth / now.z * moved.z, moved.z);
    }
    // The pixel program reads the texture only of a character with an alpha step
    // (character_depth.frag's Shade): no other character's vertices load their coordinates.
    texcoord = vec2(0.0);
    if (scene_characters.characters[character].alpha_step != 0u) {
        const vec4 transform = draws.draws[DRAW_RECORD].texcoord_transform;
        texcoord = transform.xy +
                   transform.zw * LoadTexcoord(draws.draws[DRAW_RECORD].vertices,
                                               draws.draws[DRAW_RECORD].stride,
                                               draws.draws[DRAW_RECORD].texcoord);
    }
    return true;
}
#endif

// The game's G2_CH_Main vertex programs: the view-space frame, with the normal bent toward a point
// past the material's distance from it, the decal's coordinates and the model's height for the
// reflection map.
void main() {
    Draws draws = scene_draws;
    draw_index = DRAW_RECORD;
    const Address vertices = draws.draws[DRAW_RECORD].vertices;
    const uint stride = draws.draws[DRAW_RECORD].stride;
    const uint bones = draws.draws[DRAW_RECORD].bones;
    const Address skin = draws.draws[DRAW_RECORD].skin;
    const Address palette = draws.draws[DRAW_RECORD].palette;
    // A blanked record, or a character past the table, draws nothing.
    if (!Loadable(vertices, bones, skin, palette) ||
        draws.draws[DRAW_RECORD].material - 1u >= character_room) {
        gl_Position = vec4(0.0);
        return;
    }
#ifdef CHARACTER_WARP
    // Motion Warp's frame draws what the pixel program reads, the place and the texture
    // coordinates, from the histories where they hold the vertex.
    if (WarpFromHistory()) {
        return;
    }
#endif
    const vec3 unskinned = LoadPosition(vertices, stride, draws.draws[DRAW_RECORD].position);
#ifdef SPEEDUPS
    // The position, the normal and the tangent take one blend of the bones.
    BlendedBones blended;
    if (bones != 0u) {
        blended = BlendBones(skin, palette, bones);
    }
    const vec3 model = bones != 0u ? Skinned(blended, unskinned) : unskinned;
#else
    const vec3 model = bones != 0u ? SkinPosition(unskinned, skin, palette, bones) : unskinned;
#endif
    const mat4 world_view = draws.draws[DRAW_RECORD].world_view;
    view_position = (world_view * vec4(model, 1.0)).xyz;
    vec4 clip = draws.draws[DRAW_RECORD].world_view_projection * vec4(model, 1.0);
#ifdef CHARACTER_MOTION
    KeepClip(clip, view_position, draws.draws[DRAW_RECORD].material - 1u, unskinned, skin,
             palette, bones);
#ifndef CHARACTER_WARP
    steadiness = Steadiness();
#endif
#endif
    // OpenGL depth, -w near to w far, to reverse depth, 1 near to 0 far.
    clip.z = 0.5 * (clip.w - clip.z);
    gl_Position = clip;
#ifdef CHARACTER_WARP
    // Motion Warp's frame: the vertex goes on by share of its motion since the last frame, at this
    // frame's depth. It goes on in clip space, before the divide by w: a vertex just in front of
    // the camera's plane in the last frame had a place on the screen far outside it, which, carried
    // on, threw the vertex across the screen. The motion goes on as far as it held steady, and as
    // the frame's edges let it (warp_edge.glsl).
    if (last_clip.z > 0.0) {
        const vec3 moved = ClipFromEdge(
            clip.xyw, clip.xyw + share * Steadiness() * (clip.xyw - last_clip));
        gl_Position = vec4(moved.xy, clip.z / clip.w * moved.z, moved.z);
    }
#endif

    const vec4 transform = draws.draws[DRAW_RECORD].texcoord_transform;
    texcoord = transform.xy + transform.zw * LoadTexcoord(vertices, stride,
                                                          draws.draws[DRAW_RECORD].texcoord);
    const uint decal_index = draws.draws[DRAW_RECORD].decal;
    decal_texcoord = decal_index != 0u ? DecalTexcoord(unskinned, decal_index - 1u) : vec2(0.0);
    model_xy = unskinned.xy;

    const uint normal_element = draws.draws[DRAW_RECORD].normal;
    vec3 n = (normal_element >> 8) != 0u ? LoadNormal(vertices, stride, normal_element)
                                         : vec3(0.0, 0.0, 1.0);
#ifdef SPEEDUPS
    n = bones != 0u ? Turned(blended, n) : n;
#else
    n = bones != 0u ? SkinDirection(n, skin, palette, bones) : n;
#endif
    n = mat3(world_view) * n;
    float rim = 1.0;
    const uint index = draws.draws[DRAW_RECORD].material - 1u;
    const float bias = scene_characters.characters[index].bend_bias;
    if (bias > 0.0) {
        const vec3 offset = view_position - scene_characters.characters[index].bend_position.xyz;
        const float offset_length = length(offset);
        const float range = scene_characters.characters[index].bend_range;
        const float past = max(min(range * offset_length, 1.0) - bias, 0.0);
        const float share = past / (1.0 - bias);
        rim = min(share + 0.3, 1.0);
        n = mix(offset / offset_length, n, share);
    }
    normal = vec4(normalize(n), rim);

    const uint tangent_element = draws.draws[DRAW_RECORD].tangent;
    tangent = vec4(1.0, 0.0, 0.0, 1.0);
    if ((tangent_element >> 8) != 0u) {
        const vec4 t = LoadTangent(vertices, stride, tangent_element);
#ifdef SPEEDUPS
        const vec3 turned = bones != 0u ? Turned(blended, t.xyz) : t.xyz;
#else
        const vec3 turned = bones != 0u ? SkinDirection(t.xyz, skin, palette, bones) : t.xyz;
#endif
        tangent = vec4(normalize(mat3(world_view) * turned), -t.w);
    }
    const uint color_element = draws.draws[DRAW_RECORD].vertex_color;
    vertex_color = (color_element >> 8) != 0u ? LoadVertexColor(vertices, stride, color_element)
                                              : vec4(1.0);
    draw_words = uvec4(draws.draws[DRAW_RECORD].material, draws.draws[DRAW_RECORD].texture,
                       decal_index, color_element);
}
