// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <fmt/format.h>
#include <fmt/ranges.h>

#include "common/logging/log.h"
#include "common/memory_patcher.h"
#include "graphics/gr2port/capture_boxes.h"
#include "graphics/gr2port/capture_layout.h"
#include "graphics/gr2port/capture_math.h"
#include "graphics/gr2port/capture_writer.h"
#include "graphics/gr2port/deformers.h"
#include "graphics/gr2port/dynamic_resolution.h"
#include "graphics/gr2port/meshes.h"
#include "graphics/gr2port/scene.h"
#include "graphics/gr2port/scene_ring.h"
#include "graphics/gr2port/shadow_distance.h"
#include "graphics/gr2port/shape_layout.h"
#include "graphics/gr2port/textures.h"
#include "graphics/gr2port/upscaler.h"
#include "graphics/gr2port/velocity.h"

namespace Gr2Port::Capture {

// A draw in the renderer's clip history. mesh is a deformed instance's vertex buffer, or else the
// shape; part is its first index; position is its origin in the world; history is its first vertex
// there. If unmatched is true, no unit of the last frame had its mesh and part.
struct ClipUnit {
    VAddr mesh;
    u32 part;
    u32 history;
    std::array<float, 3> position;
    bool taken;
    bool unmatched;
    u32 character;
    u32 bones;
    VAddr palette;
    u64 palette_address;
    Matrix world_view_projection;
};

// A world draw, for AddMovingDraws to find those that moved on their own. constants are the game's
// WorldView then WorldViewProj. AddMovingDraws fills place, its origin and the directions of its x
// and y axes in the world, and world_view_projection, with reversed depth.
struct WorldUnit {
    VAddr mesh;
    u32 part;
    u32 first_index;
    u32 count;
    u32 stride;
    u32 position;
    u32 bones;
    u64 vertices;
    u64 skin;
    u64 palette;
    VAddr constants;
    // Half the diagonal of the mesh's box.
    float radius;
    std::array<float, 9> place;
    Matrix world_view_projection;
};

namespace {

// The low word of the frame being captured, which marks the copies made in it.
u32 g_known_frame = 0;
// The scale the frame being captured draws its scene at (DynamicResolution), which its render
// size constants take.
float g_frame_scale = 1.0f;

// The palettes the frame's packet holds, by the game's palette and its bones: an object's casters,
// draws and outlines name one palette, apart in the lists.
struct KnownPalette {
    VAddr palette;
    u32 bones;
    u32 frame;
    u64 address;
};
constexpr u32 KnownPaletteBits = 14;
alignas(64) std::array<KnownPalette, 1u << KnownPaletteBits> g_known_palettes{};

// The outlined skinned instances whose bones the frame's blend jobs blend, by skin stream and
// palette: an object's outlines, one for each part of its mesh, read one instance's vertices.
struct KnownBlend {
    u64 skin;
    u64 palette;
    u32 frame;
    u64 address;
};
constexpr u32 KnownBlendBits = 10;
alignas(64) std::array<KnownBlend, 1u << KnownBlendBits> g_known_blends{};

KnownBlend& KnownBlendOf(u64 skin, u64 palette) {
    return g_known_blends[((skin ^ palette) * 0x9e3779b97f4a7c15ull) >> (64 - KnownBlendBits)];
}

// The frame's skinned characters and opaque casters, by their record's index, for ShareBlends.
struct SkinnedRecord {
    u32 index;
    bool caster;
    u64 skin;
    u64 palette;
};
std::vector<SkinnedRecord> g_skinned_records;

// The units of the frame g_clip_frame at g_clip_side, and at the other side those of the frame
// before it, sorted by mesh and part. An enemy draw's unit has NoClipCharacter.
std::array<std::vector<ClipUnit>, 2> g_clip_units;
std::array<u32, 2> g_clip_unit_count{};
u32 g_clip_side = 0;
u64 g_clip_frame = 0;
// The history's vertices the frame's units take, and those of its draws past the history's room.
u32 g_clip_vertices = 0;
u32 g_past_clip_vertices = 0;

inline constexpr u32 NoClipCharacter = ~0u;
// An enemy's palette: three rows of a bone's 3x4 matrix, 16 bytes each.
inline constexpr u64 EnemyBoneRowBytes = 16;
// In metres: the farthest that one of many alike draws finds itself in the last frame, and the
// farthest that a draw takes over from another shape.
inline constexpr float AlikeFarthest = 2.0f;
// A draw's unit, a last frame's unit with its mesh and part, and the square of their distance.
struct ClipPair {
    float distance;
    u32 unit;
    u32 last;
};
std::vector<ClipPair> g_clip_pairs;

bool ByMesh(const ClipUnit& a, const ClipUnit& b) {
    return std::pair{a.mesh, a.part} < std::pair{b.mesh, b.part};
}

// The square of the distance between two positions.
float DistanceSquared(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    float distance = 0.0f;
    for (u32 j = 0; j < 3; j++) {
        distance += (a[j] - b[j]) * (a[j] - b[j]);
    }
    return distance;
}

// A unit's mesh key, part and origin's x, and its index.
struct WorldKey {
    VAddr mesh;
    u32 part;
    u32 unit;
    float x;
};
// The units of the frame g_world_frame and their keys, sorted by mesh, part and x, at the side
// other than g_world_side, which takes the units of the frame being captured.
std::array<std::vector<WorldUnit>, 2> g_world_units;
std::array<std::vector<WorldKey>, 2> g_world_keys;
std::array<u32, 2> g_world_unit_count{};
u32 g_world_side = 0;
u64 g_world_frame = 0;
u64 g_world_adding = 0;

bool ByWorldKey(const WorldKey& a, const WorldKey& b) {
    return std::tuple{a.mesh, a.part, a.x} < std::tuple{b.mesh, b.part, b.x};
}

// The frame's commands, which reach the packet in one go: written item by item, they would leave
// half-full write-combined lines.
std::array<std::vector<Scene::Command>, static_cast<u32>(Scene::DrawList::Count)> g_commands;
// The world draws' lists, which CopyCommands writes nearest first, so what is drawn later fails the
// depth test. A draw's distance is its box's farthest corner's: by the nearest, the ground and
// other wide meshes drew first. It has 32 steps to each doubling from 1/8.
constexpr u32 WorldLists = static_cast<u32>(Scene::DrawList::Alpha) + 1;
constexpr u32 DepthSteps = 640;
std::array<std::vector<u16>, WorldLists> g_command_steps;
std::vector<u32> g_command_order;

u32 DepthStep(float distance) {
    constexpr float Nearest = 0.125f;
    const u32 bits = std::bit_cast<u32>(std::max(distance, Nearest));
    return std::min((bits >> 18) - (std::bit_cast<u32>(Nearest) >> 18), DepthSteps - 1);
}

// Whether an effect's material, by its pixel constants, is a plain one, which effect.frag's program
// with EFFECT_PLAIN draws.
bool PlainEffect(VAddr pixel_constants) {
    if ((Load<u32>(pixel_constants + EffectFlagsWord * 4) & (EffectLitFlag | EffectFresnelFlag)) !=
        0) {
        return false;
    }
    for (u32 layer = 0; layer < EffectLayers; layer++) {
        const u32 method = Load<u32>(pixel_constants + (EffectBlendMethodWord + layer) * 4);
        if (method != 0 && (layer >= PlainEffectLayers ||
                            (method > EffectLastColorMethod && method != EffectShiftMethod))) {
            return false;
        }
    }
    return true;
}

// Whether world.vert can read a mesh's vertices whole (Scene::WholeVertexStride): RGB32 FLOAT
// position, packed normal, RGBA8 UNORM colour if any, RG16 SINT texture coordinates and RGBA16
// FLOAT tangent if any, one right after the other.
bool WholeLayout(const Meshes::Mesh& mesh) {
    constexpr auto element = [](u32 format, u32 offset) { return format << 8 | offset; };
    const bool colored = (mesh.vertex_color >> 8) != 0;
    const bool tangent = (mesh.tangent >> 8) != 0;
    const u32 texcoord = colored ? 20 : 16;
    const u32 end = texcoord + 4 + (tangent ? 8 : 0);
    return mesh.position == element(3, 0) && mesh.normal == element(20, 12) &&
           (!colored || mesh.vertex_color == element(16, 16)) &&
           mesh.texcoord == element(12, texcoord) &&
           (!tangent || mesh.tangent == element(7, texcoord + 4)) &&
           end <= Scene::WholeVertexBytes && end <= mesh.stride;
}

// The vertices leaf.vert draws for a leaf item: two triangles for each segment of each leaf of each
// patch of three. hull holds the segments, then the leaves, counted as isolines.glsl counts them.
u32 LeafVertices(VAddr hull, u32 control_points) {
    const auto count = [](float factor) {
        return factor > 0.0f ? static_cast<u32>(std::ceil(std::clamp(factor, 1.0f, 64.0f))) : 0u;
    };
    return control_points / 3 * count(Load<float>(hull + 4)) * count(Load<float>(hull)) * 6;
}

std::array<std::vector<Scene::Command>, Scene::Cascades * Scene::CasterLists> g_caster_commands;

std::vector<Scene::VertexCommand> g_contour_commands;
std::vector<Scene::VertexCommand> g_leaf_commands;
// room.leaves commands per cascade.
std::vector<Scene::VertexCommand> g_leaf_shadow_commands;
std::vector<Scene::VertexCommand> g_branch_commands;
std::vector<Scene::Command> g_effect_commands;
std::vector<Scene::EffectRun> g_effect_runs;
std::vector<Scene::Command> g_water_commands;
// The unskinned metaball draws, then the skinned ones.
std::array<std::vector<Scene::Command>, 2> g_metaball_commands;
std::array<std::vector<Scene::Command>, Scene::EnemyLists> g_enemy_commands;
std::array<u32, Scene::EnemyLists> g_logged_enemy_items{};
std::vector<Scene::Command> g_character_glass_commands;
std::vector<u32> g_character_glass_states;
// The handles of the textures of the world's draws that change each frame.
std::vector<u32> g_dynamic_textures;
// The frame's Grass deformer records.
std::vector<VAddr> g_grass_records;

// Sizes the arrays above for packets with room: a list of draw commands holds at most two per draw,
// and a cascade's list of caster commands at most two per caster.
void HoldCommands(const Scene::Room& room) {
    const auto hold = [](auto& list, size_t count) {
        if (list.size() < count) {
            list.resize(count);
        }
    };
    const auto hold_each = [&hold](auto& lists, size_t count) {
        for (auto& list : lists) {
            hold(list, count);
        }
    };
    const size_t draws = size_t{2} * room.draws;
    hold_each(g_commands, draws);
    hold_each(g_command_steps, draws);
    hold(g_command_order, draws);
    hold_each(g_caster_commands, Scene::CasterCommands(room));
    hold_each(g_clip_units, size_t{room.characters} + room.enemy_draws);
    hold_each(g_world_units, room.draws);
    hold_each(g_world_keys, room.draws);
    hold(g_contour_commands, room.contours);
    hold(g_leaf_commands, room.leaves);
    hold(g_leaf_shadow_commands, size_t{Scene::Cascades} * room.leaves);
    hold(g_branch_commands, room.branches);
    hold(g_effect_commands, room.effect_draws);
    hold(g_effect_runs, room.effect_draws);
    hold(g_water_commands, room.water_draws);
    hold_each(g_metaball_commands, room.metaballs);
    hold_each(g_enemy_commands, room.enemy_draws);
    hold(g_character_glass_commands, room.character_glass_draws);
    hold(g_character_glass_states, room.character_glass_draws);
    hold(g_dynamic_textures, room.dynamic_textures);
}

// The wind's place in its cycle. The game keeps one per instance; only its rate shows, and only on
// instances that move fast.
float g_grass_phase = 0.0f;

// The box's x and y, from -1 to 1, to the decal's: x from 1 to 0 and y from 0 to -1.
constexpr Matrix BoxToDecal{-0.5f, 0.0f, 0.0f, 0.0f, 0.0f, -0.5f, 0.0f, 0.0f,
                            0.0f,  0.0f, 1.0f, 0.0f, 0.5f, -0.5f, 0.0f, 1.0f};

// The element of each of the engine's semantics in a vertex buffer object, for EnemyMesh: its
// offset, with its format from bit 8; 0 for a semantic it lacks or an offset off a word.
std::array<u32, 16> MeshElements(VAddr vertex_buffer) {
    const u32 element_count = Load<u16>(vertex_buffer + VertexElements);
    std::array<u32, 16> elements{};
    for (u32 semantic = 0; semantic < elements.size(); semantic++) {
        const u32 element = Load<u8>(vertex_buffer + VertexSemanticElement + semantic);
        if (element >= element_count) {
            continue;
        }
        const u32 format = Load<u8>(vertex_buffer + VertexElementInfo + 4 * element);
        const u32 offset = Load<u8>(vertex_buffer + VertexElementInfo + 4 * element + 2);
        elements[semantic] = offset % 4 == 0 ? offset | format << 8 : 0;
    }
    return elements;
}

// The game's inverse target size in a pixel constant pair, made the scene's inverse size.
void RescaleInverseSize(u32& inverse_width, u32& inverse_height) {
    const float width = std::bit_cast<float>(inverse_width);
    const float height = std::bit_cast<float>(inverse_height);
    if (!(width > 0.0f) || !(height > 0.0f)) {
        return;
    }
    const std::array<float, 4> render = RenderSize(1.0f / width, 1.0f / height);
    inverse_width = std::bit_cast<u32>(render[2]);
    inverse_height = std::bit_cast<u32>(render[3]);
}

} // namespace

void StartFrame(u64 frame) {
    g_frame_scale = DynamicResolution::Scale();
    g_known_frame = static_cast<u32>(frame);
    if (g_known_frame == 0) {
        // The low word came round: the entries of 2^32 frames ago go.
        g_known_palettes.fill({});
        g_known_blends.fill({});
    }
}

float FrameScale() {
    return g_frame_scale;
}

void CountClipVertices(u64 frame, Scene::Header& header) {
    if (g_clip_frame == frame) {
        header.clip_vertices = g_clip_vertices;
        header.past_clip_vertices = g_past_clip_vertices;
    }
}

std::array<float, 4> RenderSize(float width, float height) {
    const vk::Extent2D render = DynamicResolution::FrameExtent(
        Upscaler::RenderExtent(
            {static_cast<u32>(std::lround(width)), static_cast<u32>(std::lround(height))}),
        g_frame_scale);
    const float render_width = static_cast<float>(render.width);
    const float render_height = static_cast<float>(render.height);
    return {render_width, render_height, 1.0f / render_width, 1.0f / render_height};
}

s32 ListBound(VAddr view) {
    return static_cast<s32>(Load<u32>(view + ViewItemPoolBytes) / PooledItemBytes);
}

u32 PointLightCount(VAddr view) {
    return Load<VAddr>(view + ViewPointLights) != 0
               ? std::clamp<s32>(Load<s32>(view + ViewPointLightCount), 0,
                                 static_cast<s32>(Scene::MaxPointLights))
               : 0;
}

Writer::Writer(u8* packet, u64 address, const Scene::Room& room, u64 frame,
               std::chrono::steady_clock::time_point start)
    : room{room}, frame{frame}, part_start{start}, packet{packet},
      draws{reinterpret_cast<Scene::Draw*>(packet + Scene::DrawsOffset)},
      casters{reinterpret_cast<Scene::Caster*>(packet + Scene::CastersOffset(room))},
      palettes{packet + Scene::PalettesOffset(room)},
      palettes_address{address + Scene::PalettesOffset(room)},
      skin_jobs{reinterpret_cast<Scene::SkinJob*>(packet + Scene::SkinJobsOffset(room))},
      blend_jobs{reinterpret_cast<Scene::BlendJob*>(packet + Scene::BlendJobsOffset(room))},
      blend_groups{reinterpret_cast<u32*>(packet + Scene::BlendGroupsOffset(room))},
      soft_body_jobs{
          reinterpret_cast<Scene::SoftBodyJob*>(packet + Scene::SoftBodyJobsOffset(room))},
      decals{reinterpret_cast<Scene::Decal*>(packet + Scene::DecalsOffset(room))},
      materials{reinterpret_cast<Scene::Material*>(packet + Scene::MaterialsOffset(room))},
      characters{reinterpret_cast<Scene::Character*>(packet + Scene::CharactersOffset(room))},
      contours{reinterpret_cast<Scene::Contour*>(packet + Scene::ContoursOffset(room))},
      leaves{reinterpret_cast<Scene::Leaf*>(packet + Scene::LeavesOffset(room))},
      layer_materials{
          reinterpret_cast<Scene::LayerMaterial*>(packet + Scene::LayerMaterialsOffset(room))},
      grass{reinterpret_cast<Scene::Grass*>(packet + Scene::GrassOffset(room))},
      branch_jobs{reinterpret_cast<Scene::BranchJob*>(packet + Scene::BranchJobsOffset(room))},
      branches{reinterpret_cast<Scene::Branch*>(packet + Scene::BranchesOffset(room))},
      world_decals{reinterpret_cast<Scene::WorldDecal*>(packet + Scene::WorldDecalsOffset)},
      glass_materials{
          reinterpret_cast<Scene::GlassMaterial*>(packet + Scene::GlassMaterialsOffset(room))},
      blended{Deformers::BlendedAddress()} {
    header.room = room;
    header.blended_base = blended;
    HoldCommands(room);
    g_grass_records.clear();
    g_skinned_records.clear();
}

Scene::Room Writer::Used() const {
    Scene::Room used{
        .draws = header.draws,
        .casters = header.casters,
        .materials = header.materials,
        .layer_materials = header.layer_materials,
        .palette_rows = header.palette_rows,
        .characters = header.characters,
        .skin_jobs = header.skin_jobs,
        .blend_jobs = header.blend_jobs,
        .blended_vertices = header.blended_vertices,
        .soft_body_jobs = header.soft_body_jobs,
        .contours = header.contours,
        .contour_triangles = header.contour_triangles,
        .leaves = header.leaves,
        .grass = header.grass,
        .branch_jobs = header.branch_jobs,
        .branches = header.branches,
        .glass_materials = header.glass_materials,
        .dynamic_textures = header.dynamic_textures,
        .effect_draws = header.effects.draws,
        .water_draws = header.effects.water_draws,
        .metaballs = header.metaballs,
        .enemy_draws = header.enemies,
        .character_glass_draws = header.character_glass,
    };
    return used;
}

void Writer::EndPart(Scene::CapturePart part) {
    const auto now = std::chrono::steady_clock::now();
    header.capture_parts_ns[static_cast<u32>(part)] = static_cast<u32>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now - part_start).count());
    part_start = now;
}

void Writer::MatchCharacterClips() {
    if (g_clip_frame != frame) {
        return;
    }
    const u32 last = g_clip_side ^ 1;
    const auto begin = g_clip_units[last].begin();
    const auto end = begin + g_clip_unit_count[last];
    g_clip_pairs.clear();
    for (u32 i = 0; i < g_clip_unit_count[g_clip_side]; i++) {
        const ClipUnit& unit = g_clip_units[g_clip_side][i];
        if (unit.character == NoClipCharacter) {
            continue;
        }
        const auto [first, past] = std::equal_range(begin, end, unit, ByMesh);
        const bool alike = past - first > 1;
        for (auto other = first; other != past; other++) {
            const float distance = DistanceSquared(other->position, unit.position);
            if (!alike || distance <= AlikeFarthest * AlikeFarthest) {
                g_clip_pairs.push_back({distance, i, static_cast<u32>(other - begin)});
            }
        }
    }
    std::sort(g_clip_pairs.begin(), g_clip_pairs.end(), [](const ClipPair& a, const ClipPair& b) {
        return std::tie(a.distance, a.unit, a.last) < std::tie(b.distance, b.unit, b.last);
    });
    for (const ClipPair& pair : g_clip_pairs) {
        ClipUnit& unit = g_clip_units[g_clip_side][pair.unit];
        ClipUnit& other = g_clip_units[last][pair.last];
        if (!unit.unmatched || other.taken) {
            continue;
        }
        other.taken = true;
        unit.unmatched = false;
        characters[unit.character].last_clip_history = other.history;
    }
}

void Writer::TakeSwappedClips() {
    if (g_clip_frame != frame) {
        return;
    }
    const u32 last = g_clip_side ^ 1;
    for (u32 i = 0; i < g_clip_unit_count[g_clip_side]; i++) {
        const ClipUnit& unit = g_clip_units[g_clip_side][i];
        if (!unit.unmatched || unit.bones == 0 || unit.character == NoClipCharacter) {
            continue;
        }
        ClipUnit* nearest = nullptr;
        float nearest_distance = std::numeric_limits<float>::infinity();
        for (u32 j = 0; j < g_clip_unit_count[last]; j++) {
            ClipUnit& other = g_clip_units[last][j];
            const float distance = DistanceSquared(other.position, unit.position);
            if (!other.taken && other.part == unit.part && other.bones == unit.bones &&
                other.character != NoClipCharacter && distance < nearest_distance) {
                nearest = &other;
                nearest_distance = distance;
            }
        }
        // A shape swaps in place: a draw farther off is another character's.
        if (nearest != nullptr && nearest_distance > AlikeFarthest * AlikeFarthest) {
            nearest = nullptr;
        }
        const u32 rows = static_cast<u32>(MatrixBytes / 16) + (unit.bones + 1) * 3;
        if (nearest == nullptr) {
            continue;
        }
        if (header.palette_rows + rows > room.palette_rows) {
            past_room.palette_rows += rows;
            continue;
        }
        nearest->taken = true;
        u8* const at = palettes + u64{header.palette_rows} * 16;
        std::memcpy(at, nearest->world_view_projection.data(), MatrixBytes);
        LoadBytes(at + MatrixBytes, nearest->palette, unit.bones * BoneBytes);
        std::memset(at + MatrixBytes + unit.bones * BoneBytes, 0, BoneBytes);
        const u64 address = palettes_address + u64{header.palette_rows} * 16;
        header.palette_rows += rows;
        characters[unit.character].last_clip_history =
            Scene::ClipSwap | static_cast<u32>((address - unit.palette_address) / 16);
    }
}

void Writer::CopyCommands() {
    Copy(Scene::WaterCommandsOffset(room), g_water_commands.data(), header.effects.water_draws);
    Copy(Scene::DynamicTexturesOffset(room), g_dynamic_textures.data(), header.dynamic_textures);
    // The draw and caster commands go to the slot's copy, which the render thread reads, then
    // to the packet, a block at a time.
    SceneRing::Commands& copy = SceneRing::SlotCommands(SceneRing::WritingSlot());
    copy.draws.resize(u64{room.draws} * 2);
    Scene::Command* out = copy.draws.data();
    for (u32 list = 0; list < g_commands.size(); list++) {
        const u32 count = header.draw_commands[list];
        if (list < WorldLists) {
            // By depth step and, within a step, in the game's order.
            std::array<u32, DepthSteps + 1> first{};
            const u16* steps = g_command_steps[list].data();
            for (u32 c = 0; c < count; c++) {
                first[steps[c] + 1]++;
            }
            for (u32 step = 0; step < DepthSteps; step++) {
                first[step + 1] += first[step];
            }
            for (u32 c = 0; c < count; c++) {
                g_command_order[first[steps[c]]++] = c;
            }
            for (u32 c = 0; c < count; c++) {
                out[c] = g_commands[list][g_command_order[c]];
            }
        } else {
            std::copy_n(g_commands[list].data(), count, out);
        }
        out += count;
    }
    Copy(Scene::CommandsOffset(room), copy.draws.data(), static_cast<u64>(out - copy.draws.data()));
    copy.casters.resize(u64{Scene::Cascades} * Scene::CasterCommands(room));
    for (u32 c = 0; c < Scene::Cascades; c++) {
        for (u32 list = 0; list < Scene::CasterLists; list++) {
            std::copy_n(g_caster_commands[c * Scene::CasterLists + list].data(),
                        header.caster_commands[c][list],
                        copy.casters.data() + Scene::FirstCasterCommand(header, c, list));
        }
        const u32 first = Scene::FirstCasterCommand(header, c, 0);
        const u32 end = Scene::FirstCasterCommand(header, c, Scene::CasterLists);
        Copy(Scene::CasterCommandsOffset(room) + first * sizeof(Scene::Command),
             copy.casters.data() + first, end - first);
    }
    Copy(Scene::ContourCommandsOffset(room), g_contour_commands.data(), header.contours);
    Copy(Scene::LeafCommandsOffset(room), g_leaf_commands.data(), header.leaf_commands);
    for (u32 c = 0; c < Scene::Cascades; c++) {
        Copy(Scene::LeafShadowCommandsOffset(room) +
                 u64{c} * room.leaves * sizeof(Scene::VertexCommand),
             g_leaf_shadow_commands.data() + u64{c} * room.leaves, header.leaf_shadow_commands[c]);
    }
    if (header.grass != 0) {
        const Scene::VertexCommand grass_command{.instance_count = 1};
        Copy(Scene::GrassCommandOffset, &grass_command, 1);
    }
    Copy(Scene::BranchCommandsOffset(room), g_branch_commands.data(), header.branches);
    for (u32 list = 0; list < g_metaball_commands.size(); list++) {
        Copy(Scene::MetaballCommandsOffset(room) +
                 u64{list} * room.metaballs * sizeof(Scene::Command),
             g_metaball_commands[list].data(), header.metaball_commands[list]);
    }
    for (u32 list = 0; list < Scene::EnemyLists; list++) {
        Copy(Scene::EnemyCommandsOffset(room) +
                 u64{list} * room.enemy_draws * sizeof(Scene::Command),
             g_enemy_commands[list].data(), header.enemy_commands[list]);
    }
    Copy(Scene::CharacterGlassCommandsOffset(room), g_character_glass_commands.data(),
         header.character_glass);
    Copy(Scene::CharacterGlassStatesOffset(room), g_character_glass_states.data(),
         header.character_glass);
}

void Writer::SetProjection(const Matrix& projection) {
    // A perspective projection's w is the view's -z, and its reversed depth a w + b.
    depth_from_w = projection[2] == 0.0f && projection[3] == 0.0f && projection[6] == 0.0f &&
                   projection[7] == 0.0f && projection[11] == -1.0f && projection[15] == 0.0f;
    depth_scale = 0.5 * (1.0 + projection[10]);
    depth_offset = -0.5 * projection[14];
}

void Writer::SetSky(u32 cube, const std::array<float, 3>& background) {
    header.sky = cube;
    std::memcpy(header.background, background.data(), sizeof(header.background));
}

void Writer::SetDepthBias(u32 cascade, float constant, float slope) {
    header.depth_bias[cascade][0] = constant;
    header.depth_bias[cascade][1] = slope;
}

void Writer::SetCasterClip(u32 cascade, u32 table, const float* matrix) {
    CasterClip& clip = caster_clips[cascade * Scene::CasterTables + table];
    for (u32 j = 0; j < 4; j++) {
        const double x = matrix[4 * j];
        const double y = matrix[4 * j + 1];
        const double w = matrix[4 * j + 3];
        clip.planes[0][j] = x - w;
        clip.planes[1][j] = -x - w;
        clip.planes[2][j] = y - w;
        clip.planes[3][j] = -y - w;
        clip.sizes[0][j] = std::abs(x) + std::abs(w);
        clip.sizes[1][j] = std::abs(y) + std::abs(w);
    }
}

void Writer::Add(VAddr item, const Category& category) {
    const VAddr submesh = Load<VAddr>(item + ItemSubmesh);
    const VAddr index_buffer = Load<VAddr>(item + ItemIndexBuffer);
    const VAddr constants = Load<VAddr>(item + category.constants);
    const VAddr shape = index_buffer - ShapeIndexBuffer;
    if (submesh == 0 || index_buffer == 0 || constants == 0 ||
        Load<u16>(submesh + SubmeshRanges) == 0) {
        header.dropped++;
        return;
    }
    if (header.draws == room.draws) {
        header.dropped++;
        past_room.draws++;
        return;
    }
    const Meshes::Mesh* mesh = Meshes::Get(shape);
    if (mesh == nullptr) {
        header.dropped++;
        return;
    }
    const u32 first = Load<u32>(submesh + SubmeshFirstIndex) + Load<u32>(submesh + SubmeshRange);
    const u32 count = Load<u32>(submesh + SubmeshRange + 4);
    Skin skin;
    u64 vertices = mesh->vertices;
    if (u64{first} + count > mesh->indices) {
        header.dropped++;
        return;
    }
    const VAddr vertex_buffer = Load<VAddr>(item + ItemVertexBuffer);
    if (vertex_buffer != shape + ShapeVertexBuffer) {
        // The game's compute has deformed the vertices; the renderer's copy holds its own.
        vertices = Deformers::Get(vertex_buffer, shape, *mesh, frame).vertices;
        if (vertices == 0) {
            header.deformed_waiting++;
            return;
        }
        header.deformed++;
    } else if (!ReadSkin(item, shape, *mesh, skin)) {
        header.dropped++;
        return;
    }
    header.indices += count;
    header.skinned += skin.bones != 0;
    header.max_indices = std::max(header.max_indices, count);
    u32 texture = 0;
    if (category.texture != None) {
        const VAddr object = Load<VAddr>(item + category.texture);
        if (object != 0) {
            texture = Textures::Get(object);
            header.untextured += texture == 0;
        }
    }
    const VAddr material = category.material != None ? Load<VAddr>(item + category.material) : 0;
    const void* color_scale = NoScale.data();
    const void* texcoord_transform = NoTransform.data();
    if (material != 0 && category.color_scale != None) {
        color_scale = reinterpret_cast<const void*>(material + category.color_scale);
    }
    if (material != 0 && category.texcoord_transform != None) {
        texcoord_transform = reinterpret_cast<const void*>(material + category.texcoord_transform);
    }
    u32 material_index = 0;
    bool alpha_tested = false;
    // The game's world passes cull back faces; G2_BG_Main does by the material's flag.
    bool culled = true;
    if (category.main_material && material != 0) {
        const u32 flags = Load<u32>(item + MainFlags);
        culled = (flags & MainFlagCull) != 0;
        alpha_tested =
            (flags & MainFlagAlpha) != 0 || Load<float>(material + MainPunchThrough) < 1.0f;
        material_index = AddMainMaterial(item, flags, constants, material, *mesh);
    }
    if (category.gem && material != 0) {
        material_index = AddGem(item, material);
        alpha_tested = material_index != 0 && Load<float>(material + GemPunchThrough) < 1.0f;
    }
    if (category.layers && material != 0) {
        material_index = AddLayers(item, constants, material);
        alpha_tested = material_index != 0 && Load<float>(material + LayerPunchThrough) < 1.0f;
    }
    if (category.rooms && material != 0) {
        material_index = AddRooms(item, constants, material);
        alpha_tested = material_index != 0 && Load<float>(material + RoomsPunchThrough) < 1.0f;
    }
    // These categories' materials each take a Character.
    if ((category.character || category.interior || category.lambert || category.vision) &&
        (material == 0 || header.characters == room.characters)) {
        header.dropped_characters += material != 0;
        past_room.characters += material != 0;
        header.dropped++;
        return;
    }
    // Only draws with a Character take decals, so the decals have the characters' room.
    u32 decal = 0;
    if (material != 0 && category.decal != None) {
        decal = AddDecal(constants, material, Load<VAddr>(item + category.decal));
    }
    if (category.character) {
        const VAddr mesh_key = vertex_buffer != shape + ShapeVertexBuffer ? vertex_buffer : shape;
        const std::pair<u32, u32> clip =
            category.glow ? std::pair{Scene::NoClipHistory, Scene::NoClipHistory}
                          : ClipHistory(mesh_key, first, *mesh, skin, constants, material);
        material_index = AddCharacter(item, constants, material, category.glow, clip);
    }
    if (category.interior) {
        const VAddr mesh_key = vertex_buffer != shape + ShapeVertexBuffer ? vertex_buffer : shape;
        material_index =
            AddInterior(item, material, ClipHistory(mesh_key, first, *mesh, skin, constants, 0));
    }
    if (category.lambert) {
        material_index = AddLambert(constants, material);
    }
    if (category.vision) {
        const VAddr screen = VisionScreenObject(item);
        texture = ScreenTexture(screen, true);
        texcoord_transform = VisionTexcoord.data();
        material_index = AddVision(item, material, screen, category.glow);
    }
    if (category.glass) {
        if (material == 0 || mesh->normal == 0 || mesh->tangent == 0) {
            header.dropped_glass++;
            header.dropped++;
            return;
        }
        if (header.glass_materials == room.glass_materials) {
            header.dropped_glass++;
            header.dropped++;
            past_room.glass_materials++;
            return;
        }
        LoadBytes(&glass_materials[header.glass_materials], material, sizeof(Scene::GlassMaterial));
        material_index = ++header.glass_materials;
    }
    u32 stencil = 0;
    if (category.self_translucent) {
        stencil = Load<u8>(item + SelfTranslucentStencil);
        if (material == 0 || stencil == 0 || stencil > Scene::SelfTranslucentLists) {
            header.dropped++;
            return;
        }
    }
    const Scene::DrawList list =
        category.self_translucent
            ? static_cast<Scene::DrawList>(static_cast<u32>(Scene::DrawList::SelfTranslucent1) +
                                           stencil - 1)
        : category.glass    ? Scene::DrawList::Glass
        : category.interior ? Scene::DrawList::Interior
        : category.lambert  ? Scene::DrawList::Lambert
        : category.vision ? (category.glow ? Scene::DrawList::VisionGlow : Scene::DrawList::Vision)
        : category.character
            ? (category.glow ? Scene::DrawList::CharacterGlow : Scene::DrawList::Character)
        : alpha_tested ? (culled ? Scene::DrawList::AlphaCulled : Scene::DrawList::Alpha)
                       : (culled ? Scene::DrawList::OpaqueCulled : Scene::DrawList::Opaque);
    const u32 i = header.draws++;
    Scene::Draw& draw = draws[i];
    // Lambert's vertex constants start with WorldViewProj, which fills both matrices.
    Matrix projected = Load<Matrix>(constants + (category.lambert ? 0 : MatrixBytes));
    const bool world = static_cast<u32>(list) <= static_cast<u32>(Scene::DrawList::Alpha);
    if (world || category.lambert) {
        ReverseDepth(projected);
    }
    LoadBytes(draw.world_view, constants, MatrixBytes);
    std::memcpy(draw.world_view_projection, projected.data(), MatrixBytes);
    std::memcpy(draw.color_scale, color_scale, sizeof(draw.color_scale));
    std::memcpy(draw.texcoord_transform, texcoord_transform, sizeof(draw.texcoord_transform));
    draw.vertices = vertices;
    // world.vert reads the vertices of a world draw of its mesh's own vertex data whole.
    draw.stride = mesh->stride;
    if (world && vertices == mesh->vertices && WholeLayout(*mesh)) {
        draw.stride |= Scene::WholeVertexStride |
                       ((mesh->vertex_color >> 8) != 0 ? Scene::WholeVertexColor : 0) |
                       ((mesh->tangent >> 8) != 0 ? Scene::WholeVertexTangent : 0);
    }
    draw.position = mesh->position;
    draw.texcoord = mesh->texcoord;
    draw.texture = texture;
    draw.skin = skin.stream;
    draw.palette = skin.palette;
    draw.bones = skin.bones;
    draw.decal = decal;
    draw.normal = mesh->normal;
    draw.tangent = mesh->tangent;
    draw.vertex_color = mesh->vertex_color;
    draw.material = material_index;
    draw.material_flags = world && material_index != 0 ? material_flags : 0;
    draw.blended = 0;
    if (skin.bones != 0 &&
        (category.character || category.interior || category.lambert || category.vision)) {
        g_skinned_records.push_back({i, false, skin.stream, skin.palette});
    }
    // With the characters' motion measured, the frame's moving world draws are measured too.
    if (world && Velocity::CharacterMotion()) {
        AddWorldUnit({
            .mesh = vertex_buffer != shape + ShapeVertexBuffer ? vertex_buffer : shape,
            .part = first,
            .first_index = mesh->first_index + first,
            .count = count,
            .stride = mesh->stride,
            .position = mesh->position,
            .bones = skin.bones,
            .vertices = vertices,
            .skin = skin.stream,
            .palette = skin.palette,
            .constants = constants,
            .radius = 0.5f * std::hypot(mesh->box_high[0] - mesh->box_low[0],
                                        mesh->box_high[1] - mesh->box_low[1],
                                        mesh->box_high[2] - mesh->box_low[2]),
        });
    }
    // World draws of the mesh's own positions leave out the chunks outside the view.
    const float* world_view_projection = reinterpret_cast<const float*>(constants) + 16;
    if (world && skin.bones == 0 && vertices == mesh->vertices && mesh->chunks > 1 &&
        AddViewChunks(list, world_view_projection, *mesh, first, count, i)) {
        return;
    }
    const u32 step =
        world ? DepthStep(BoxDistance(world_view_projection, mesh->box_low, mesh->box_high)) : 0;
    const bool own = world && skin.bones == 0 && vertices == mesh->vertices;
    AddDrawCommand(list, mesh->first_index + first, count, i, step,
                   own ? Meshes::RoundedOffset(*mesh) : 0);
}

void Writer::AddDrawCommand(Scene::DrawList list, u32 first_index, u32 count, u32 draw, u32 step,
                            u32 rounded) {
    const u32 index = static_cast<u32>(list);
    u32& commands = header.draw_commands[index];
    if (index < WorldLists) {
        g_command_steps[index][commands] = static_cast<u16>(step);
    }
    g_commands[index][commands++] = {
        .index_count = count,
        .instance_count = 1,
        .first_index = first_index,
        .vertex_offset = static_cast<s32>(rounded),
        .first_instance = draw,
    };
}

bool Writer::AddViewChunks(Scene::DrawList list, const float* world_view_projection,
                           const Meshes::Mesh& mesh, u32 first, u32 count, u32 draw) {
    constexpr double Rounding = 0x1p-16;
    constexpr u32 MaxRuns = 64;
    const float* m = world_view_projection;
    std::array<double, 3> magnitude;
    for (u32 k = 0; k < 3; k++) {
        magnitude[k] =
            std::max(std::abs(double{mesh.box_low[k]}), std::abs(double{mesh.box_high[k]}));
    }
    // w + x, w - x, w + y, w - y, w + z and w - z of the column-major matrix m.
    struct Plane {
        std::array<double, 3> normal;
        std::array<double, 3> size;
        double offset;
        double rounding;
    };
    std::array<Plane, 6> planes;
    for (u32 p = 0; p < planes.size(); p++) {
        const u32 axis = p / 2;
        const double sign = p % 2 == 0 ? 1.0 : -1.0;
        double terms = std::abs(double{m[15]}) + std::abs(double{m[12 + axis]});
        for (u32 k = 0; k < 3; k++) {
            planes[p].normal[k] = double{m[4 * k + 3]} + sign * double{m[4 * k + axis]};
            planes[p].size[k] = std::abs(planes[p].normal[k]);
            terms +=
                (std::abs(double{m[4 * k + 3]}) + std::abs(double{m[4 * k + axis]})) * magnitude[k];
        }
        planes[p].offset = double{m[15]} + sign * double{m[12 + axis]};
        planes[p].rounding = Rounding * terms;
        if (!std::isfinite(planes[p].rounding)) {
            return false;
        }
    }
    // The first half of a node is looked at before its second, so the runs come in order.
    const u32 first_chunk = first / Meshes::ChunkIndices;
    const u32 end_chunk =
        std::min((first + count + Meshes::ChunkIndices - 1) / Meshes::ChunkIndices, mesh.chunks);
    struct Node {
        u32 index;
        u32 low;
        u32 high;
    };
    std::array<Node, 64> stack;
    u32 depth = 0;
    stack[depth++] = {0, 0, mesh.chunks};
    std::array<std::array<u32, 2>, MaxRuns> runs;
    // The view distance of the farthest box corner of the chunks drawn.
    float farthest = -std::numeric_limits<float>::infinity();
    u32 run_count = 0;
    const Meshes::ChunkBox own = OwnBox(mesh);
    while (depth != 0) {
        const Node node = stack[--depth];
        if (node.high <= first_chunk || node.low >= end_chunk) {
            continue;
        }
        const Meshes::ChunkBox& box =
            node.index == 0 && mesh.tree_starts_at_box ? own : mesh.chunk_tree[node.index];
        std::array<double, 3> centre;
        std::array<double, 3> half;
        for (u32 k = 0; k < 3; k++) {
            centre[k] = 0.5 * (double{box.low[k]} + double{box.high[k]});
            half[k] = 0.5 * (double{box.high[k]} - double{box.low[k]});
        }
        bool outside = false;
        bool inside = true;
        for (const Plane& plane : planes) {
            const double middle = plane.normal[0] * centre[0] + plane.normal[1] * centre[1] +
                                  plane.normal[2] * centre[2] + plane.offset;
            const double reach =
                plane.size[0] * half[0] + plane.size[1] * half[1] + plane.size[2] * half[2];
            // A box without bounds compares false and stays.
            if (middle + reach < -plane.rounding) {
                outside = true;
                break;
            }
            inside = inside && middle - reach >= 0.0;
        }
        if (outside) {
            continue;
        }
        if (!inside && node.high - node.low > 1) {
            const u32 middle = (node.low + node.high) / 2;
            stack[depth++] = {node.index + 2 * (middle - node.low), middle, node.high};
            stack[depth++] = {node.index + 1, node.low, middle};
            continue;
        }
        const u32 low = std::max(node.low, first_chunk);
        const u32 high = std::min(node.high, end_chunk);
        double corner = double{m[15]};
        for (u32 k = 0; k < 3; k++) {
            corner += double{m[4 * k + 3]} * centre[k] + std::abs(double{m[4 * k + 3]}) * half[k];
        }
        farthest = std::max(farthest, std::isfinite(corner) ? static_cast<float>(corner) : m[15]);
        if (run_count != 0 && (runs[run_count - 1][1] == low || run_count == MaxRuns)) {
            // The next chunks, or with no room for a run, the chunks between too.
            runs[run_count - 1][1] = high;
        } else {
            runs[run_count++] = {low, high};
        }
    }
    // Past the room for runs, one command draws from the first run to the last.
    if (run_count > 1 && header.view_runs + run_count - 1 > room.draws) {
        runs[0][1] = runs[run_count - 1][1];
        run_count = 1;
    }
    if (run_count != 0) {
        header.view_runs += run_count - 1;
    }
    // The draw's runs share one step, so they stay in the order of its indices.
    const u32 step = DepthStep(farthest);
    u32 drawn = 0;
    for (u32 run = 0; run < run_count; run++) {
        const u32 start = std::max(first, runs[run][0] * Meshes::ChunkIndices);
        const u32 end = std::min(first + count, runs[run][1] * Meshes::ChunkIndices);
        drawn += end - start;
        AddDrawCommand(list, mesh.first_index + start, end - start, draw, step,
                       Meshes::RoundedOffset(mesh));
    }
    header.view_culled_indices += count - drawn;
    return true;
}

void Writer::AddContour(VAddr item) {
    const VAddr submesh = Load<VAddr>(item + ItemSubmesh);
    const VAddr index_buffer = Load<VAddr>(item + ItemIndexBuffer);
    const VAddr vertex_constants = Load<VAddr>(item + ContourVertexConstants);
    const VAddr geometry_constants = Load<VAddr>(item + ContourGeometryConstants);
    const VAddr pixel_constants = Load<VAddr>(item + ContourPixelConstants);
    const VAddr shape = index_buffer - ShapeIndexBuffer;
    if (submesh == 0 || index_buffer == 0 || vertex_constants == 0 || geometry_constants == 0 ||
        pixel_constants == 0 || Load<u16>(submesh + SubmeshRanges) < ContourMinRanges) {
        header.dropped_contours++;
        return;
    }
    if (header.contours == room.contours) {
        header.dropped_contours++;
        past_room.contours++;
        return;
    }
    const Meshes::Mesh* mesh = Meshes::Get(shape);
    if (mesh == nullptr || mesh->normal == 0) {
        header.dropped_contours++;
        return;
    }
    const u32 first =
        Load<u32>(submesh + SubmeshFirstIndex) + Load<u32>(submesh + SubmeshAdjacencyRange);
    const u32 count = Load<u32>(submesh + SubmeshAdjacencyRange + 4);
    Skin skin;
    u64 vertices = mesh->vertices;
    const VAddr vertex_buffer = Load<VAddr>(item + ItemVertexBuffer);
    if (u64{first} + count > mesh->indices) {
        header.dropped_contours++;
        return;
    }
    const u32 triangles = count / 6;
    if (triangles > room.contour_triangles - header.contour_triangles) {
        header.dropped_contours++;
        past_room.contour_triangles += triangles;
        return;
    }
    if (vertex_buffer != shape + ShapeVertexBuffer) {
        vertices = Deformers::Get(vertex_buffer, shape, *mesh, frame).vertices;
        if (vertices == 0) {
            header.dropped_contours++;
            return;
        }
    } else if (!ReadSkin(item, shape, *mesh, skin)) {
        header.dropped_contours++;
        return;
    }
    const u32 i = header.contours++;
    Scene::Contour& contour = contours[i];
    LoadBytes(contour.vertex_constants, vertex_constants, sizeof(contour.vertex_constants));
    LoadBytes(contour.geometry_constants, geometry_constants, sizeof(contour.geometry_constants));
    LoadBytes(contour.pixel_constants, pixel_constants, sizeof(contour.pixel_constants));
    contour.vertices = vertices;
    contour.stride = mesh->stride;
    contour.position = mesh->position;
    contour.normal = mesh->normal;
    contour.bones = skin.bones;
    contour.skin = skin.stream;
    contour.palette = skin.palette;
    contour.first_index = mesh->first_index + first;
    const u32 first_triangle = header.contour_triangles;
    contour.first_triangle = first_triangle;
    contour.blended = Blended(skin, *mesh, vertices);
    header.contour_triangles += triangles;
    // contour.vert draws six vertices a ribbon. contour_edges.comp adds them for the ribbons it
    // lists, from the record's first, with room for a triangle's three.
    g_contour_commands[i] = {
        .vertex_count = 0,
        .instance_count = 1,
        .first_vertex = first_triangle * 18,
        .first_instance = i,
    };
}

void Writer::AddEffects(VAddr view) {
    struct Entry {
        u32 key;
        u32 group;
        u32 id;
        u32 depth;
    };
    static std::vector<Entry> entries;
    const VAddr items = Load<VAddr>(view + ViewItems);
    const u32 point_lights = PointLightCount(view);
    for (u32 list = 0; list < Scene::EffectLists; list++) {
        const VAddr bounds = view + ViewEffectLists + list * ViewEffectListBytes;
        const VAddr begin = Load<VAddr>(bounds);
        const VAddr end = Load<VAddr>(bounds + 8);
        const u64 listed = end > begin ? (end - begin) / EffectEntryBytes : 0;
        const u32 count = static_cast<u32>(std::min<u64>(listed, ListBound(view)));
        header.effects.dropped += static_cast<u32>(listed - count);
        if (entries.size() < count) {
            entries.resize(count);
        }
        for (u32 i = 0; i < count; i++) {
            const VAddr entry = begin + i * EffectEntryBytes;
            entries[i] = {
                .key = Load<u32>(entry),
                .group = Load<u8>(entry + 4),
                .id = Load<u16>(entry + 6),
                .depth = Load<u16>(entry + 8),
            };
        }
        std::sort(entries.begin(), entries.begin() + count, [](const Entry& a, const Entry& b) {
            if (a.id != b.id) {
                return a.id < b.id;
            }
            if (a.group != b.group) {
                return a.group < b.group;
            }
            return a.depth > b.depth;
        });
        for (u32 i = 1; i < count; i++) {
            if (entries[i].id == entries[i - 1].id) {
                entries[i].depth = std::min(entries[i].depth, entries[i - 1].depth);
            }
        }
        for (u32 i = 1; i < count; i++) {
            const Entry entry = entries[i];
            u32 at = i;
            for (; at > 0 && entries[at - 1].depth < entry.depth; at--) {
                entries[at] = entries[at - 1];
            }
            entries[at] = entry;
        }
        for (u32 i = 0; i < count; i++) {
            if (entries[i].key >> ItemKeyCategoryShift != EffectCategory) {
                header.effects.unported++;
                continue;
            }
            AddEffect(KeyItem(items, entries[i].key), list, point_lights);
        }
    }
    std::memcpy(packet + Scene::EffectCommandsOffset(room), g_effect_commands.data(),
                header.effects.draws * sizeof(Scene::Command));
    std::memcpy(packet + Scene::EffectRunsOffset(room), g_effect_runs.data(),
                header.effects.runs * sizeof(Scene::EffectRun));
}

u32 Writer::ReflectionCubeOf(VAddr view) {
    const VAddr probes = Load<VAddr>(view + ViewSkies);
    const s32 count = Load<s32>(view + ViewSkyCount);
    VAddr heaviest = 0;
    for (s32 i = 0; i < count; i++) {
        const VAddr probe = probes + i * SkyBytes;
        if (Load<VAddr>(probe + SkyCube) != 0 &&
            (heaviest == 0 || Load<float>(probe + SkyWeight) > Load<float>(heaviest + SkyWeight))) {
            heaviest = probe;
        }
    }
    return heaviest != 0 ? Textures::GetCube(Load<VAddr>(heaviest + SkyCube)) : 0;
}

void Writer::AddWater(VAddr item, VAddr view) {
    Scene::EffectHeader& effects = header.effects;
    const VAddr submesh = Load<VAddr>(item + ItemSubmesh);
    const VAddr index_buffer = Load<VAddr>(item + ItemIndexBuffer);
    const VAddr vertex_constants = Load<VAddr>(item + WaterVertexConstants);
    const VAddr pixel_constants = Load<VAddr>(item + WaterPixelConstants);
    const VAddr shape = index_buffer - ShapeIndexBuffer;
    if (submesh == 0 || index_buffer == 0 || vertex_constants == 0 || pixel_constants == 0 ||
        Load<u16>(submesh + SubmeshRanges) == 0) {
        effects.dropped_water++;
        return;
    }
    if (effects.water_draws == room.water_draws) {
        effects.dropped_water++;
        past_room.water_draws++;
        return;
    }
    const Meshes::Mesh* mesh = Meshes::Get(shape);
    if (mesh == nullptr) {
        effects.dropped_water++;
        return;
    }
    const u32 first = Load<u32>(submesh + SubmeshFirstIndex) + Load<u32>(submesh + SubmeshRange);
    const u32 count = Load<u32>(submesh + SubmeshRange + 4);
    u64 vertices = mesh->vertices;
    const VAddr vertex_buffer = Load<VAddr>(item + ItemVertexBuffer);
    if (vertex_buffer != shape + ShapeVertexBuffer) {
        vertices = Deformers::Get(vertex_buffer, shape, *mesh, frame).vertices;
    }
    if (u64{first} + count > mesh->indices || vertices == 0) {
        effects.dropped_water++;
        return;
    }
    const u32 i = effects.water_draws++;
    Scene::WaterDraw& out =
        reinterpret_cast<Scene::WaterDraw*>(packet + Scene::WaterDrawsOffset(room))[i];
    LoadBytes(out.vertex_constants, vertex_constants, sizeof(out.vertex_constants));
    LoadBytes(out.pixel_constants, pixel_constants, sizeof(out.pixel_constants));
    out.pixel_constants[WaterPointLightsWord] = PointLightCount(view);
    out.pixel_constants[WaterBarrierCountWord] =
        std::min(Load<u32>(view + ViewWaterBarrierCount), WaterMaxBarriers);
    LoadBytes(out.pixel_constants + WaterBarrierWord, view + ViewWaterBarriers, WaterBarrierBytes);
    out.mesh.vertices = vertices;
    out.mesh.skin = 0;
    out.mesh.palette = 0;
    out.mesh.stride = mesh->stride;
    out.mesh.position = mesh->position;
    out.mesh.texcoord = mesh->texcoord;
    out.mesh.texcoord1 = mesh->texcoord1;
    out.mesh.normal = mesh->normal;
    out.mesh.tangent = mesh->tangent;
    out.mesh.vertex_color = mesh->vertex_color;
    out.mesh.displacement = Textures::Get(Load<VAddr>(item + WaterDisplacement));
    for (u32 t = 0; t < WaterMaps.size(); t++) {
        out.mesh.textures[t] = Textures::Get(Load<VAddr>(item + WaterMaps[t]));
    }
    out.mesh.reflection = ReflectionCubeOf(view);
    g_water_commands[i] = {
        .index_count = count,
        .instance_count = 1,
        .first_index = mesh->first_index + first,
        .vertex_offset = 0,
        .first_instance = i,
    };
}

void Writer::AddMetaball(VAddr item, std::span<const MetaballSphereOf> spheres) {
    const VAddr submesh = Load<VAddr>(item + ItemSubmesh);
    const VAddr index_buffer = Load<VAddr>(item + ItemIndexBuffer);
    const VAddr vertex_constants = Load<VAddr>(item + MetaballVertexConstants);
    const VAddr pixel_constants = Load<VAddr>(item + MetaballPixelConstants);
    const VAddr shape = index_buffer - ShapeIndexBuffer;
    if (submesh == 0 || index_buffer == 0 || vertex_constants == 0 || pixel_constants == 0 ||
        Load<u16>(submesh + SubmeshRanges) == 0) {
        header.dropped_metaballs++;
        return;
    }
    if (header.metaballs == room.metaballs) {
        header.dropped_metaballs++;
        past_room.metaballs++;
        return;
    }
    const Meshes::Mesh* mesh = Meshes::Get(shape);
    if (mesh == nullptr) {
        header.dropped_metaballs++;
        return;
    }
    const u32 first = Load<u32>(submesh + SubmeshFirstIndex) + Load<u32>(submesh + SubmeshRange);
    const u32 count = Load<u32>(submesh + SubmeshRange + 4);
    if (u64{first} + count > mesh->indices) {
        header.dropped_metaballs++;
        return;
    }
    Skin skin;
    u64 vertices = mesh->vertices;
    const VAddr vertex_buffer = Load<VAddr>(item + ItemVertexBuffer);
    if (vertex_buffer != shape + ShapeVertexBuffer) {
        vertices = Deformers::Get(vertex_buffer, shape, *mesh, frame).vertices;
        if (vertices == 0) {
            header.dropped_metaballs++;
            return;
        }
    } else if (!ReadSkin(item, shape, *mesh, skin)) {
        header.dropped_metaballs++;
        return;
    }
    std::array<u32, sizeof(Scene::MetaballDraw::vertex_constants) / sizeof(u32)> constants;
    LoadBytes(constants.data(), vertex_constants, sizeof(constants));
    const auto sphere = Load<std::array<float, 4>>(item + MetaballSphere);
    u32 neighbours = 0;
    for (const MetaballSphereOf& other : spheres) {
        if (neighbours == MetaballNeighbours) {
            break;
        }
        if (other.item == item) {
            continue;
        }
        const float dx = sphere[0] - other.sphere[0];
        const float dy = sphere[1] - other.sphere[1];
        const float dz = sphere[2] - other.sphere[2];
        if (std::sqrt(dx * dx + dy * dy + dz * dz) < sphere[3] + other.sphere[3] + MetaballReach) {
            const std::array<float, 4> neighbour{other.sphere[0], other.sphere[1], other.sphere[2],
                                                 1.0f / (other.sphere[3] + MetaballReach)};
            std::memcpy(constants.data() + MetaballNeighbourWord + neighbours * 4, neighbour.data(),
                        sizeof(neighbour));
            neighbours++;
        }
    }
    constants[MetaballNeighbourCountWord] = neighbours;
    const u32 i = header.metaballs++;
    Scene::MetaballDraw& out =
        reinterpret_cast<Scene::MetaballDraw*>(packet + Scene::MetaballDrawsOffset(room))[i];
    std::memcpy(out.vertex_constants, constants.data(), sizeof(out.vertex_constants));
    LoadBytes(out.pixel_constants, pixel_constants, sizeof(out.pixel_constants));
    const VAddr displacement = Load<VAddr>(item + MetaballDisplacement);
    out.mesh = {
        .vertices = vertices,
        .skin = skin.stream,
        .palette = skin.palette,
        .stride = SkinnedStride(mesh->stride, skin),
        .position = mesh->position,
        .texcoord = mesh->texcoord,
        .texcoord1 = mesh->texcoord1,
        .normal = mesh->normal,
        .tangent = mesh->tangent,
        .vertex_color = mesh->vertex_color,
        .displacement = Textures::Get(displacement),
    };
    const u32 list = skin.bones != 0 ? 1 : 0;
    g_metaball_commands[list][header.metaball_commands[list]++] = {
        .index_count = count,
        .instance_count = 1,
        .first_index = mesh->first_index + first,
        .vertex_offset = 0,
        .first_instance = i,
    };
}

void Writer::AddEnemy(VAddr item, bool core, VAddr view, VAddr frame_graph, u32 core_lists) {
    const VAddr submesh = Load<VAddr>(item + ItemSubmesh);
    const VAddr index_buffer = Load<VAddr>(item + ItemIndexBuffer);
    const VAddr vertex_constants =
        Load<VAddr>(item + (core ? EnemyCoreVertexConstants : EnemyVertexConstants));
    const VAddr pixel_constants =
        Load<VAddr>(item + (core ? EnemyCorePixelConstants : EnemyPixelConstants));
    const VAddr shape = index_buffer - ShapeIndexBuffer;
    if (submesh == 0 || index_buffer == 0 || vertex_constants == 0 || pixel_constants == 0 ||
        Load<u16>(submesh + SubmeshRanges) == 0) {
        header.dropped_enemies++;
        return;
    }
    if (header.enemies == room.enemy_draws) {
        header.dropped_enemies++;
        past_room.enemy_draws++;
        return;
    }
    const Meshes::Mesh* mesh = Meshes::Get(shape);
    if (mesh == nullptr) {
        header.dropped_enemies++;
        return;
    }
    Skin skin;
    u64 vertices = mesh->vertices;
    const VAddr vertex_buffer = Load<VAddr>(item + ItemVertexBuffer);
    const bool deformed = vertex_buffer != shape + ShapeVertexBuffer;
    if (deformed) {
        // The game's compute has deformed the vertices; the renderer's copy holds its own.
        vertices = Deformers::Get(vertex_buffer, shape, *mesh, frame).vertices;
    } else if (!ReadSkin(item, shape, *mesh, skin)) {
        header.dropped_enemies++;
        return;
    }
    const bool skinned = skin.stream != 0;
    const u32 first = Load<u32>(submesh + SubmeshFirstIndex) + Load<u32>(submesh + SubmeshRange);
    const u32 count = Load<u32>(submesh + SubmeshRange + 4);
    if (u64{first} + count > mesh->indices || vertices == 0) {
        header.dropped_enemies++;
        return;
    }
    std::array<u32, sizeof(Scene::EnemyDraw::pixel_constants) / sizeof(u32)> pixels{};
    LoadBytes(pixels.data(), pixel_constants, core ? EnemyCorePixelBytes : EnemyPixelBytes);
    if (!core) {
        // The body programs turn the pixel's position into screen coordinates with these.
        RescaleInverseSize(pixels[10], pixels[11]);
        RescaleInverseSize(pixels[110], pixels[111]);
        LoadBytes(pixels.data() + EnemyShWord, frame_graph + FrameGraphSh, EnemyShBytes);
        pixels[EnemyPointLightsWord] = PointLightCount(view);
    }
    if (core && core_lists == Scene::EnemyAlphaLists) {
        const VAddr alpha = Load<VAddr>(item + EnemyCoreAlpha);
        if (alpha != 0) {
            LoadBytes(pixels.data() + EnemyCorePixelBytes / sizeof(u32), alpha,
                      EnemyCoreAlphaBytes);
        }
    }
    const VAddr vb = shape + ShapeVertexBuffer;
    const u32 element_count = Load<u16>(vb + VertexElements);
    const std::array<u32, 16> elements = MeshElements(vb);
    // A texture object's handle, by its T# when the texture hooks never saw the object.
    u32 by_sharp = 0;
    const auto handle = [this, &by_sharp](VAddr object) -> u32 {
        const u32 known = Textures::Get(object);
        if (known != 0 || object == 0) {
            return known;
        }
        const u32 found = ScreenTexture(object, true);
        by_sharp += found != 0 ? 1 : 0;
        return found;
    };
    const u32 i = header.enemies++;
    Scene::EnemyDraw& out =
        reinterpret_cast<Scene::EnemyDraw*>(packet + Scene::EnemyDrawsOffset(room))[i];
    LoadBytes(out.vertex_constants, vertex_constants,
              core ? EnemyCoreVertexBytes : EnemyVertexBytes);
    std::memcpy(out.pixel_constants, pixels.data(), sizeof(out.pixel_constants));
    Scene::EnemyMesh enemy_mesh{
        .vertices = vertices,
        .skin = skin.stream,
        .palette = skin.palette,
        .stride = SkinnedStride(mesh->stride, skin),
        .displacement = core ? 0 : handle(Load<VAddr>(item + EnemyDisplacement)),
    };
    std::memcpy(enemy_mesh.elements, elements.data(), sizeof(enemy_mesh.elements));
    const bool boss = !core && Load<u8>(item + EnemyVariant) != 0;
    const std::span<const u64> maps =
        core ? std::span<const u64>{EnemyCoreMaps}
             : std::span<const u64>{EnemyMaps}.first(boss ? EnemyMaps.size() : EnemyBodyMaps);
    for (u32 t = 0; t < maps.size(); t++) {
        enemy_mesh.maps[t] = handle(Load<VAddr>(item + maps[t]));
    }
    out.mesh = enemy_mesh;
    const u32 list = (core ? core_lists : (boss ? 2 : 0)) + (skinned ? 1 : 0);
    // The characters' depth draws these lists, with their motion. A draw's origin is its first
    // bone's, or else its own, under the World that starts the vertex constants.
    std::pair clip{Scene::NoClipHistory, Scene::NoClipHistory};
    if (list < Scene::EnemySelfTranslucentLists) {
        const auto world = Load<Matrix>(vertex_constants);
        std::array<float, 3> bone{};
        if (skin.bones != 0) {
            for (u32 row = 0; row < 3; row++) {
                bone[row] = Load<float>(skin.source + EnemyBoneRowBytes * row + 12);
            }
        }
        std::array<float, 3> position;
        for (u32 j = 0; j < 3; j++) {
            position[j] = world[j] * bone[0] + world[4 + j] * bone[1] + world[8 + j] * bone[2] +
                          world[12 + j];
        }
        clip = ClipPlace(
            {
                .mesh = deformed ? vertex_buffer : shape,
                .part = first,
                .position = position,
                .character = NoClipCharacter,
                .bones = skin.bones,
            },
            *mesh);
    }
    out.clip_history = clip.first;
    out.last_clip_history = clip.second;
    g_enemy_commands[list][header.enemy_commands[list]++] = {
        .index_count = count,
        .instance_count = 1,
        .first_index = mesh->first_index + first,
        .vertex_offset = 0,
        .first_instance = i,
    };
    if (g_logged_enemy_items[list] < LoggedEnemyItems) {
        g_logged_enemy_items[list]++;
        std::string text;
        for (u32 semantic = 0; semantic < elements.size(); semantic++) {
            if (elements[semantic] != 0 || (semantic == 0 && element_count != 0)) {
                text += fmt::format(" {}:{}@{}", semantic, elements[semantic] >> 8,
                                    elements[semantic] & 0xff);
            }
        }
        LOG_INFO(Render_Vulkan,
                 "GR2port enemies: mesh {:#x} in list {}, stride {}, deformed {}, {} bones, "
                 "skin stream {:#x}, core program {}, semantic:format@offset{}; displacement "
                 "{}, maps {}, {} by T#",
                 shape, list, mesh->stride, deformed, skin.bones, Load<VAddr>(item + ItemSkin),
                 core ? Load<u8>(item + EnemyCoreSkinned) : 0, text, enemy_mesh.displacement,
                 fmt::join(enemy_mesh.maps, " "), by_sharp);
    }
}

void Writer::AddCharacterGlass(VAddr item) {
    const VAddr submesh = Load<VAddr>(item + ItemSubmesh);
    const VAddr index_buffer = Load<VAddr>(item + ItemIndexBuffer);
    const VAddr vertex_constants = Load<VAddr>(item + CharacterGlassVertexConstants);
    const VAddr pixel_constants = Load<VAddr>(item + CharacterGlassPixelConstants);
    const u32 blend = Load<u32>(item + CharacterGlassBlend);
    const VAddr shape = index_buffer - ShapeIndexBuffer;
    if (submesh == 0 || index_buffer == 0 || vertex_constants == 0 || pixel_constants == 0 ||
        blend >= CharacterGlassBlendModes || Load<u16>(submesh + SubmeshRanges) == 0) {
        header.dropped_character_glass++;
        return;
    }
    if (header.character_glass == room.character_glass_draws) {
        header.dropped_character_glass++;
        past_room.character_glass_draws++;
        return;
    }
    const Meshes::Mesh* mesh = Meshes::Get(shape);
    if (mesh == nullptr) {
        header.dropped_character_glass++;
        return;
    }
    Skin skin;
    u64 vertices = mesh->vertices;
    const VAddr vertex_buffer = Load<VAddr>(item + ItemVertexBuffer);
    if (vertex_buffer != shape + ShapeVertexBuffer) {
        // The game's compute has deformed the vertices; the renderer's copy holds its own.
        vertices = Deformers::Get(vertex_buffer, shape, *mesh, frame).vertices;
    } else if (!ReadSkin(item, shape, *mesh, skin)) {
        header.dropped_character_glass++;
        return;
    }
    const u32 first = Load<u32>(submesh + SubmeshFirstIndex) + Load<u32>(submesh + SubmeshRange);
    const u32 count = Load<u32>(submesh + SubmeshRange + 4);
    if (u64{first} + count > mesh->indices || vertices == 0) {
        header.dropped_character_glass++;
        return;
    }
    const u32 i = header.character_glass++;
    Scene::CharacterGlassDraw& out = reinterpret_cast<Scene::CharacterGlassDraw*>(
        packet + Scene::CharacterGlassDrawsOffset(room))[i];
    LoadBytes(out.vertex_constants, vertex_constants, CharacterGlassVertexBytes);
    LoadBytes(out.pixel_constants, pixel_constants, CharacterGlassPixelBytes);
    Scene::EnemyMesh glass_mesh{
        .vertices = vertices,
        .skin = skin.stream,
        .palette = skin.palette,
        .stride = SkinnedStride(mesh->stride, skin),
    };
    const std::array<u32, 16> elements = MeshElements(shape + ShapeVertexBuffer);
    std::memcpy(glass_mesh.elements, elements.data(), sizeof(glass_mesh.elements));
    for (u32 t = 0; t < CharacterGlassMaps.size(); t++) {
        const VAddr object = Load<VAddr>(item + CharacterGlassMaps[t]);
        glass_mesh.maps[t] = Textures::Get(object);
    }
    out.mesh = glass_mesh;
    g_character_glass_commands[i] = {
        .index_count = count,
        .instance_count = 1,
        .first_index = mesh->first_index + first,
        .vertex_offset = 0,
        .first_instance = i,
    };
    g_character_glass_states[i] = blend | (skin.stream != 0 ? Scene::CharacterGlassSkinned : 0);
}

void Writer::AddEffect(VAddr item, u32 list, u32 point_lights) {
    Scene::EffectHeader& effects = header.effects;
    const VAddr submesh = Load<VAddr>(item + ItemSubmesh);
    const VAddr index_buffer = Load<VAddr>(item + ItemIndexBuffer);
    const VAddr vertex_constants = Load<VAddr>(item + EffectVertexConstants);
    const VAddr pixel_constants = Load<VAddr>(item + EffectPixelConstants);
    const VAddr shape = index_buffer - ShapeIndexBuffer;
    if (submesh == 0 || index_buffer == 0 || vertex_constants == 0 || pixel_constants == 0 ||
        Load<u16>(submesh + SubmeshRanges) == 0) {
        effects.dropped++;
        return;
    }
    if (effects.draws == room.effect_draws) {
        effects.dropped++;
        past_room.effect_draws++;
        return;
    }
    const Meshes::Mesh* mesh = Meshes::Get(shape);
    if (mesh == nullptr) {
        effects.dropped++;
        return;
    }
    const u32 first = Load<u32>(submesh + SubmeshFirstIndex) + Load<u32>(submesh + SubmeshRange);
    const u32 count = Load<u32>(submesh + SubmeshRange + 4);
    if (u64{first} + count > mesh->indices) {
        effects.dropped++;
        return;
    }
    Skin skin;
    u64 vertices = mesh->vertices;
    const VAddr vertex_buffer = Load<VAddr>(item + ItemVertexBuffer);
    if (vertex_buffer != shape + ShapeVertexBuffer) {
        vertices = Deformers::Get(vertex_buffer, shape, *mesh, frame).vertices;
        if (vertices == 0) {
            effects.dropped++;
            return;
        }
    } else if (!ReadSkin(item, shape, *mesh, skin)) {
        effects.dropped++;
        return;
    }
    const u32 i = effects.draws++;
    Scene::EffectDraw& out =
        reinterpret_cast<Scene::EffectDraw*>(packet + Scene::EffectDrawsOffset(room))[i];
    LoadBytes(out.vertex_constants, vertex_constants, sizeof(out.vertex_constants));
    LoadBytes(out.pixel_constants, pixel_constants, sizeof(out.pixel_constants));
    out.pixel_constants[EffectPointLightsWord] = point_lights;
    out.mesh.vertices = vertices;
    out.mesh.skin = skin.stream;
    out.mesh.palette = skin.palette;
    out.mesh.stride = SkinnedStride(mesh->stride, skin);
    out.mesh.position = mesh->position;
    out.mesh.texcoord = mesh->texcoord;
    out.mesh.texcoord1 = mesh->texcoord1;
    out.mesh.normal = mesh->normal;
    out.mesh.tangent = mesh->tangent;
    out.mesh.vertex_color = mesh->vertex_color;
    out.mesh.displacement = Textures::Get(Load<VAddr>(item + EffectDisplacement));
    for (u32 t = 0; t < 4; t++) {
        out.mesh.textures[t] = Textures::Get(Load<VAddr>(item + EffectColorMaps + t * 8));
    }
    g_effect_commands[i] = {
        .index_count = count,
        .instance_count = 1,
        .first_index = mesh->first_index + first,
        .vertex_offset = 0,
        .first_instance = i,
    };
    const u32 mode = Load<u16>(item + EffectBlendMode);
    const u32 blend = mode < EffectBlendModes ? mode : 0;
    const u32 depth_mode = Load<u8>(item + EffectDepthMode) >> EffectDepthModeShift;
    const u32 skinned = skin.bones != 0 ? 1 : 0;
    const u32 plain = PlainEffect(pixel_constants) ? 1 : 0;
    effects.lists |= 1u << list;
    for (u32 layer = 0; layer < EffectLayers; layer++) {
        if (Load<u32>(pixel_constants + (EffectBlendMethodWord + layer) * 4) ==
            EffectBackgroundMethod) {
            effects.background |= 1u << list;
        }
    }
    if (effects.runs != 0) {
        Scene::EffectRun& last = g_effect_runs[effects.runs - 1];
        if (last.list == list && last.blend == blend && last.depth_mode == depth_mode &&
            last.skinned == skinned && last.plain == plain) {
            last.count++;
            return;
        }
    }
    g_effect_runs[effects.runs++] = {
        .list = list,
        .blend = blend,
        .depth_mode = depth_mode,
        .skinned = skinned,
        .plain = plain,
        .first = i,
        .count = 1,
    };
}

void Writer::AddWorldDecal(VAddr record, const DecalView& view) {
    const VAddr color = Load<VAddr>(record + WorldDecalColor);
    const VAddr normal = Load<VAddr>(record + WorldDecalNormal);
    const u32 color_map = Textures::Get(color);
    if (color_map == 0) {
        header.dropped_world_decals++;
        return;
    }
    const Matrix box = Load<Matrix>(record);
    const Matrix world_view = Multiply(box, view.view);
    const Matrix world_view_projection = Multiply(world_view, view.projection);
    const Matrix view_to_decal = Multiply(Multiply(view.inverse_view, Invert(box)), BoxToDecal);
    const float axis = std::sqrt(world_view[8] * world_view[8] + world_view[9] * world_view[9] +
                                 world_view[10] * world_view[10]);
    Scene::WorldDecal& out = world_decals[header.world_decals++];
    std::memcpy(out.world_view, world_view.data(), MatrixBytes);
    std::memcpy(out.world_view_projection, world_view_projection.data(), MatrixBytes);
    std::memcpy(out.view_to_decal, view_to_decal.data(), MatrixBytes);
    LoadBytes(out.color_scale, record + WorldDecalScales,
              sizeof(out.color_scale) + sizeof(out.normal_scale) + sizeof(out.color_transform) +
                  sizeof(out.normal_transform));
    out.parallax[0] = -world_view[8] / axis;
    out.parallax[1] = -world_view[9] / axis;
    out.parallax[2] = -world_view[10] / axis;
    out.parallax[3] = Load<float>(record + WorldDecalParallax) * WorldDecalParallaxScale;
    out.roughness = Load<float>(record + WorldDecalRoughness);
    out.metallic = Load<float>(record + WorldDecalMetallic);
    out.translucency = Load<float>(record + WorldDecalTranslucency);
    out.color_map = color_map;
    out.normal_map = Textures::Get(normal);
    // Whether the whole box is within the view's depth, by more than the vertex program's sums
    // can differ from these. The far margin is small: depth nears w with distance.
    const float* m = world_view_projection.data();
    bool front = true;
    for (u32 corner = 0; corner < 8; corner++) {
        const float x = (corner & 1) != 0 ? 1.0f : -1.0f;
        const float y = (corner & 2) != 0 ? 1.0f : -1.0f;
        const float z = (corner & 4) != 0 ? 1.0f : 0.0f;
        const float depth = m[2] * x + m[6] * y + m[10] * z + m[14];
        const float w = m[3] * x + m[7] * y + m[11] * z + m[15];
        front = front && w > 0.0f && depth > -0.99f * w && w - depth > 1e-5f * w;
    }
    std::vector<u8>& fronts = SceneRing::SlotCommands(SceneRing::WritingSlot()).decal_fronts;
    fronts.resize(header.world_decals);
    fronts.back() = front ? 1 : 0;
}

void Writer::AddBranchJob(VAddr record) {
    const VAddr vertex_buffer = Load<VAddr>(record + BranchOutput);
    const VAddr shape = Load<VAddr>(record + BranchShape);
    const VAddr constants = Load<VAddr>(record + BranchConstants);
    if (vertex_buffer == 0 || shape == 0 || constants == 0) {
        header.dropped_branch_jobs++;
        return;
    }
    if (header.branch_jobs == room.branch_jobs) {
        header.dropped_branch_jobs++;
        past_room.branch_jobs++;
        return;
    }
    const Meshes::Mesh* mesh = Meshes::Get(shape);
    const u32 segments = Load<u32>(constants + BranchVertexCount) / PatchVertices;
    if (mesh == nullptr || !IsBranchMesh(*mesh) || segments == 0 ||
        u64{segments} * PatchVertices * mesh->stride > mesh->vertex_bytes) {
        header.dropped_branch_jobs++;
        return;
    }
    const Deformers::Copy copy = BranchCopy(vertex_buffer, shape, *mesh);
    if (copy.state == 0) {
        header.dropped_branch_jobs++;
        return;
    }
    Scene::BranchJob& job = branch_jobs[header.branch_jobs++];
    LoadBytes(job.world, constants, 3 * MatrixBytes);
    job.source = mesh->vertices;
    job.destination = copy.vertices;
    job.state = copy.state;
    job.segments = segments;
    job.cycle = Load<float>(constants + BranchCycle);
    job.cluster_scale = Load<float>(constants + BranchClusterScale);
    header.branch_groups =
        std::max(header.branch_groups, (segments + BranchGroupSize - 1) / BranchGroupSize);
}

void Writer::AddBranch(VAddr item) {
    const VAddr hull = Load<VAddr>(item + LeafHullConstants);
    const VAddr domain = Load<VAddr>(item + LeafDomainConstants);
    const VAddr pixel = Load<VAddr>(item + BranchPixelConstants);
    const Meshes::Mesh* mesh = nullptr;
    u64 address = 0;
    u32 vertices = 0;
    u32 texture = 0;
    if (hull == 0 || domain == 0 || pixel == 0 ||
        !ReadBranchItem(item, BranchItemVertexCount, mesh, address, vertices, texture) ||
        !IsBranchMesh(*mesh)) {
        header.dropped_branches++;
        return;
    }
    if (header.branches == room.branches) {
        header.dropped_branches++;
        past_room.branches++;
        return;
    }
    const u32 segments = std::max(static_cast<u32>(std::ceil(Load<float>(hull))), 1u);
    const u32 i = header.branches++;
    Scene::Branch& branch = branches[i];
    LoadBytes(branch.world_view_projection, domain, MatrixBytes);
    LoadBytes(branch.eye, domain + BranchEye,
              sizeof(branch.eye) + sizeof(branch.uv_range) + sizeof(branch.tip_color) +
                  sizeof(branch.root_color));
    branch.vertices = address;
    branch.stride = mesh->stride;
    branch.segments = segments;
    branch.texture = texture;
    LoadBytes(&branch.tip_width, domain + BranchWidths, 2 * sizeof(float));
    LoadBytes(&branch.alpha_reference, pixel, BranchPixelCount * sizeof(float));
    g_branch_commands[i] = {
        .vertex_count = vertices / PatchVertices * segments * QuadVertices,
        .instance_count = 1,
        .first_vertex = 0,
        .first_instance = i,
    };
}

void Writer::AddLeaf(VAddr item) {
    const VAddr hull = Load<VAddr>(item + LeafHullConstants);
    const VAddr domain = Load<VAddr>(item + LeafDomainConstants);
    const VAddr pixel = Load<VAddr>(item + LeafPixelConstants);
    const Meshes::Mesh* mesh = nullptr;
    u64 address = 0;
    u32 vertices = 0;
    u32 texture = 0;
    if (hull == 0 || domain == 0 || pixel == 0 ||
        !ReadBranchItem(item, LeafVertexCount, mesh, address, vertices, texture)) {
        header.dropped_leaves++;
        return;
    }
    if (header.leaves == room.leaves) {
        header.dropped_leaves++;
        past_room.leaves++;
        return;
    }
    const u32 i = header.leaves++;
    Scene::Leaf& leaf = leaves[i];
    LoadBytes(leaf.world_view_projection, domain, MatrixBytes);
    LoadBytes(leaf.world, domain + LeafWorld, 2 * MatrixBytes);
    LoadBytes(leaf.tip_color, pixel, sizeof(leaf.tip_color) + sizeof(leaf.root_color));
    leaf.vertices = address;
    leaf.stride = mesh->stride;
    leaf.position = mesh->position;
    leaf.texture = texture;
    LoadBytes(&leaf.tessellation, hull, 2 * sizeof(float));
    LoadBytes(&leaf.direction, domain + LeafShape, LeafShapeValues * sizeof(float));
    LoadBytes(&leaf.alpha_reference, pixel + LeafPixelValues, LeafPixelCount * sizeof(float));
    g_leaf_commands[header.leaf_commands++] = {
        .vertex_count = LeafVertices(hull, vertices),
        .instance_count = 1,
        .first_vertex = 0,
        .first_instance = i,
    };
}

void Writer::AddLeafShadow(VAddr item) {
    const u32 mask = Load<u8>(item + CasterMask) & header.cascades;
    if (mask == 0) {
        return;
    }
    const VAddr hull = Load<VAddr>(item + LeafHullConstants);
    const VAddr domain = Load<VAddr>(item + LeafDomainConstants);
    const VAddr pixel = Load<VAddr>(item + LeafPixelConstants);
    const Meshes::Mesh* mesh = nullptr;
    u64 address = 0;
    u32 vertices = 0;
    u32 texture = 0;
    if (hull == 0 || domain == 0 || pixel == 0 ||
        !ReadBranchItem(item, LeafVertexCount, mesh, address, vertices, texture)) {
        header.dropped_leaves++;
        return;
    }
    if (header.leaves == room.leaves) {
        header.dropped_leaves++;
        past_room.leaves++;
        return;
    }
    const u32 i = header.leaves++;
    // The fields the shadow stages read, in order: the packet is write-combined.
    Scene::Leaf& leaf = leaves[i];
    LoadBytes(leaf.world, domain + LeafShadowWorld, MatrixBytes);
    leaf.vertices = address;
    leaf.stride = mesh->stride;
    leaf.position = mesh->position;
    leaf.texture = texture;
    LoadBytes(&leaf.tessellation, hull, 2 * sizeof(float));
    LoadBytes(&leaf.direction, domain + LeafShadowShape, LeafShapeValues * sizeof(float));
    leaf.alpha_reference = Load<float>(pixel);
    leaf.punch_through = Load<float>(pixel + 4);
    for (u32 c = 0; c < Scene::Cascades; c++) {
        if ((mask >> c & 1) == 0) {
            continue;
        }
        g_leaf_shadow_commands[c * room.leaves + header.leaf_shadow_commands[c]++] = {
            .vertex_count = LeafVertices(hull, vertices),
            .instance_count = 1,
            .first_vertex = 0,
            .first_instance = i,
        };
    }
}

void Writer::AddGrassRecord(VAddr record) {
    g_grass_records.push_back(record);
}

void Writer::AddGrass(VAddr item, const GrassView& view) {
    const VAddr arguments = Load<VAddr>(item + GrassArguments);
    const VAddr geometry = Load<VAddr>(item + GrassGeometryConstants);
    const VAddr pixel = Load<VAddr>(item + GrassPixelConstants);
    const VAddr color = Load<VAddr>(item + GrassColor);
    const VAddr normal = Load<VAddr>(item + GrassNormal);
    const auto record = std::ranges::find_if(g_grass_records, [arguments](VAddr candidate) {
        return Load<VAddr>(candidate + GrassRecordArguments) == arguments;
    });
    if (record == g_grass_records.end() || geometry == 0 || pixel == 0 || color == 0) {
        header.dropped_grass++;
        return;
    }
    if (header.grass == room.grass) {
        header.dropped_grass++;
        past_room.grass++;
        return;
    }
    const VAddr constants = Load<VAddr>(*record + GrassRecordConstants);
    const Meshes::Mesh* mesh = Meshes::Get(Load<VAddr>(*record + GrassRecordShape));
    const u32 vertices = constants != 0 ? Load<u32>(constants + GrassVertexCount) : 0;
    const u32 color_map = Textures::Get(color);
    if (mesh == nullptr || mesh->stride != GrassVertexBytes || vertices < 2 ||
        u64{vertices} * GrassVertexBytes > mesh->vertex_bytes || color_map == 0) {
        header.dropped_grass++;
        return;
    }
    const Matrix world = Load<Matrix>(constants);
    const Matrix world_view = Multiply(world, view.view);
    const Matrix world_view_projection = Multiply(world, view.view_projection);
    const float speed = Load<float>(constants + GrassExtraForce + 12);
    const bool moving = speed > GrassMovingForce;
    if (moving) {
        grass_advance = std::max(grass_advance, 2.0f * speed * view.time_step);
    }
    const u32 tufts = vertices / 2;
    Scene::Grass& out = grass[header.grass];
    LoadBytes(out.world, constants, 2 * MatrixBytes);
    std::memcpy(out.world_view, world_view.data(), MatrixBytes);
    std::memcpy(out.world_view_projection, world_view_projection.data(), MatrixBytes);
    LoadBytes(out.extra_force, constants + GrassExtraForce, sizeof(out.extra_force));
    out.tufts = mesh->vertices;
    out.tuft_count = tufts;
    LoadBytes(&out.clip_min, constants + GrassClipRange, 2 * sizeof(float));
    LoadBytes(&out.coherency, constants + GrassShapeValues, GrassShapeValueCount * sizeof(float));
    out.cluster_scale = view.cluster_scale;
    out.phase = moving ? g_grass_phase : 0.0f;
    LoadBytes(out.draw_world_view_projection, geometry, MatrixBytes);
    LoadBytes(out.eye, geometry + GrassEye, sizeof(out.eye));
    LoadBytes(out.tip_color, pixel, sizeof(out.tip_color) + sizeof(out.root_color));
    out.width = Load<float>(geometry + GrassWidth);
    LoadBytes(&out.alpha_reference, pixel + GrassPixelValues, GrassPixelCount * sizeof(float));
    out.color_map = color_map;
    out.normal_map = Textures::Get(normal);
    header.grass++;
    header.grass_groups =
        std::max(header.grass_groups, (tufts + GrassGroupSize - 1) / GrassGroupSize);
}

void Writer::AdvanceGrassPhase() {
    g_grass_phase = std::fmod(g_grass_phase + grass_advance, FullTurn);
}

void Writer::AddCaster(VAddr item, const CasterCategory& category) {
    const u32 mask = Load<u8>(item + CasterMask) & header.cascades;
    if (mask == 0) {
        return;
    }
    const VAddr submesh = Load<VAddr>(item + ItemSubmesh);
    const VAddr index_buffer = Load<VAddr>(item + ItemIndexBuffer);
    const VAddr world = Load<VAddr>(item + CasterWorld);
    const VAddr range = Load<VAddr>(item + category.range);
    const VAddr shape = index_buffer - ShapeIndexBuffer;
    if (submesh == 0 || index_buffer == 0 || world == 0) {
        header.dropped_casters++;
        return;
    }
    if (header.casters == room.casters) {
        header.dropped_casters++;
        past_room.casters++;
        return;
    }
    u32 first = 0;
    u32 count = 0;
    if (range == 0) {
        if (Load<u16>(submesh + SubmeshRanges) == 0) {
            return;
        }
        first = Load<u32>(submesh + SubmeshFirstIndex) + Load<u32>(submesh + SubmeshRange);
        count = Load<u32>(submesh + SubmeshRange + 4);
    } else {
        first = Load<u32>(submesh + SubmeshFirstIndex);
        count = Load<u32>(range + SubmeshRange) - (Load<u32>(submesh + SubmeshRange) + first) +
                Load<u32>(range + SubmeshRange + 4) + Load<u32>(range + SubmeshFirstIndex);
    }
    const Meshes::Mesh* mesh = Meshes::Get(shape);
    if (mesh == nullptr || count == 0 || u64{first} + count > mesh->indices) {
        header.dropped_casters++;
        return;
    }
    Skin skin;
    u64 vertices = mesh->vertices;
    const VAddr vertex_buffer = Load<VAddr>(item + ItemVertexBuffer);
    if (vertex_buffer != shape + ShapeVertexBuffer) {
        vertices = Deformers::Get(vertex_buffer, shape, *mesh, frame).vertices;
        if (vertices == 0) {
            header.dropped_casters++;
            return;
        }
        header.deformed_casters++;
    } else if (!ReadSkin(item, shape, *mesh, skin)) {
        header.dropped_casters++;
        return;
    }
    header.skinned_casters += skin.bones != 0;
    const u8 flags = Load<u8>(item + CasterFlags);
    const u32 table = (flags & 0x10) != 0 ? 1 : (flags & 0x20) != 0 ? 2 : 0;
    // A reference below 0 passes every texel, and a fade of 1 every fragment: the caster is
    // opaque. A fading caster without a texture reads the white one.
    float alpha_reference = -1.0f;
    float fade = 1.0f;
    u32 texture = 0;
    if (category.constants != None) {
        const VAddr constants = Load<VAddr>(item + category.constants);
        const VAddr object = Load<VAddr>(item + category.texture);
        if (constants != 0) {
            fade = Load<float>(constants + 4);
        }
        if (constants != 0 && object != 0 && mesh->texcoord != 0) {
            alpha_reference = Load<float>(constants);
            texture = Textures::Get(object);
        }
    }
    const bool alpha_tested = (alpha_reference >= 0.0f && texture != 0) || fade < 1.0f;
    const u32 list = (alpha_tested ? 2 : 0) + ((flags & 0x08) != 0 ? 0 : 1);
    // A caster that is neither deformed nor skinned draws its mesh's positions as they are.
    const bool boxed = vertices == mesh->vertices && skin.bones == 0;
    u32 within = 0;
    u32 held = mask;
    if (boxed) {
        held = CascadesHolding(caster_clips, mask, table, reinterpret_cast<const float*>(world),
                               MeshBox(*mesh), within);
    } else if (skin.bones != 0) {
        held = CascadesHolding(caster_clips, mask, table, reinterpret_cast<const float*>(world),
                               SkinnedBox(*mesh, skin.source, skin.bones), within);
    }
    // Chunks hold whole triangles of a caster that starts on one.
    const bool chunked = boxed && mesh->chunks != 0 && first % 3 == 0;
    if (held == 0) {
        return;
    }
    // The far cascades draw the simpler copy of a static opaque caster's mesh, at about the
    // scale of the mesh's own units, which the copy's grid is in.
    const bool simpler_far = boxed && !alpha_tested && mesh->shadow_chunks != nullptr &&
                             first % 3 == 0 && count % 3 == 0 &&
                             ScaleAtMost(reinterpret_cast<const float*>(world), 1.25f);
    const u32 i = header.casters++;
    Scene::Caster& caster = casters[i];
    LoadBytes(caster.world, world, MatrixBytes);
    caster.vertices = vertices;
    caster.stride = mesh->stride;
    caster.position = mesh->position;
    caster.skin = skin.stream;
    caster.palette = skin.palette;
    caster.bones = skin.bones;
    // An alpha-tested caster also reads the mesh's texture coordinates.
    if (skin.bones != 0 && !alpha_tested) {
        g_skinned_records.push_back({i, true, skin.stream, skin.palette});
    }
    caster.table = table;
    caster.texture = texture;
    caster.texcoord = mesh->texcoord;
    caster.alpha_reference = alpha_reference;
    caster.fade = fade;
    const u32 simpler_from = ShadowDistance::SimplerFrom();
    for (u32 c = 0; c < Scene::Cascades; c++) {
        if ((held >> c & 1) == 0) {
            continue;
        }
        const bool simpler = simpler_far && c >= simpler_from;
        // The chunks outside a cascade that does not hold the whole caster are left out.
        if (chunked && (within >> c & 1) == 0 &&
            AddCasterChunks(c, list, table, reinterpret_cast<const float*>(world), *mesh, first,
                            count, i, simpler)) {
            continue;
        }
        AddCasterRange(c, list, *mesh, first, count, i, simpler);
    }
}

void Writer::AddCasterRange(u32 c, u32 list, const Meshes::Mesh& mesh, u32 first, u32 count,
                            u32 caster, bool simpler) {
    if (simpler) {
        const u32 start = Meshes::ShadowIndex(mesh, first);
        const u32 end = Meshes::ShadowIndex(mesh, first + count);
        header.caster_indices[c] += end - start;
        if (end != start) {
            AddCasterCommand(c, list, mesh.shadow_first_index + start, end - start, caster);
        }
        return;
    }
    header.caster_indices[c] += count;
    AddCasterCommand(c, list, mesh.first_index + first, count, caster);
}

void Writer::AddCasterCommand(u32 c, u32 list, u32 first_index, u32 count, u32 caster) {
    u32& n = header.caster_commands[c][list];
    g_caster_commands[c * Scene::CasterLists + list][n++] = {
        .index_count = count,
        .instance_count = 1,
        .first_index = first_index,
        .vertex_offset = 0,
        .first_instance = caster,
    };
}

bool Writer::AddCasterChunks(u32 c, u32 list, u32 table, const float* world,
                             const Meshes::Mesh& mesh, u32 first, u32 count, u32 caster,
                             bool simpler) {
    constexpr double Rounding = 0x1p-16;
    constexpr u32 MaxRuns = 64;
    if (world[3] != 0.0f || world[7] != 0.0f || world[11] != 0.0f || world[15] != 1.0f) {
        return false;
    }
    // The largest magnitudes the terms of a world position take over the mesh.
    std::array<double, 3> magnitude{};
    for (u32 i = 0; i < 3; i++) {
        magnitude[i] = std::abs(world[12 + i]);
        for (u32 k = 0; k < 3; k++) {
            const double middle = 0.5 * (double{mesh.box_low[k]} + double{mesh.box_high[k]});
            const double reach = 0.5 * (double{mesh.box_high[k]} - double{mesh.box_low[k]});
            magnitude[i] += std::abs(double{world[4 * k + i]}) * (std::abs(middle) + reach);
        }
    }
    // Each side plane over the mesh's own positions, and its value's rounding at a vertex.
    struct Plane {
        std::array<double, 3> normal;
        std::array<double, 3> size;
        double offset;
        double rounding;
    };
    const CasterClip& clip = caster_clips[c * Scene::CasterTables + table];
    std::array<Plane, 4> planes;
    for (u32 p = 0; p < planes.size(); p++) {
        const std::array<double, 4>& plane = clip.planes[p];
        const std::array<double, 4>& sizes = clip.sizes[p / 2];
        for (u32 k = 0; k < 3; k++) {
            planes[p].normal[k] =
                plane[0] * world[4 * k] + plane[1] * world[4 * k + 1] + plane[2] * world[4 * k + 2];
            planes[p].size[k] = std::abs(planes[p].normal[k]);
        }
        planes[p].offset =
            plane[0] * world[12] + plane[1] * world[13] + plane[2] * world[14] + plane[3];
        planes[p].rounding = Rounding * (sizes[0] * magnitude[0] + sizes[1] * magnitude[1] +
                                         sizes[2] * magnitude[2] + sizes[3]);
    }
    // The first half of a node is looked at before its second, so the runs come in order.
    const u32 first_chunk = first / Meshes::ChunkIndices;
    const u32 end_chunk =
        std::min((first + count + Meshes::ChunkIndices - 1) / Meshes::ChunkIndices, mesh.chunks);
    struct Node {
        u32 index;
        u32 low;
        u32 high;
    };
    std::array<Node, 64> stack;
    u32 depth = 0;
    stack[depth++] = {0, 0, mesh.chunks};
    std::array<std::array<u32, 2>, MaxRuns> runs;
    u32 run_count = 0;
    const Meshes::ChunkBox own = OwnBox(mesh);
    while (depth != 0) {
        const Node node = stack[--depth];
        if (node.high <= first_chunk || node.low >= end_chunk) {
            continue;
        }
        const Meshes::ChunkBox& box =
            node.index == 0 && mesh.tree_starts_at_box ? own : mesh.chunk_tree[node.index];
        std::array<double, 3> centre;
        std::array<double, 3> half;
        for (u32 k = 0; k < 3; k++) {
            centre[k] = 0.5 * (double{box.low[k]} + double{box.high[k]});
            half[k] = 0.5 * (double{box.high[k]} - double{box.low[k]});
        }
        bool outside = false;
        bool inside = true;
        for (const Plane& plane : planes) {
            const double middle = plane.normal[0] * centre[0] + plane.normal[1] * centre[1] +
                                  plane.normal[2] * centre[2] + plane.offset;
            const double reach =
                plane.size[0] * half[0] + plane.size[1] * half[1] + plane.size[2] * half[2];
            // A box without bounds compares false and stays.
            if (middle - reach > plane.rounding) {
                outside = true;
                break;
            }
            inside = inside && middle + reach <= 0.0;
        }
        if (outside) {
            continue;
        }
        if (!inside && node.high - node.low > 1) {
            const u32 middle = (node.low + node.high) / 2;
            stack[depth++] = {node.index + 2 * (middle - node.low), middle, node.high};
            stack[depth++] = {node.index + 1, node.low, middle};
            continue;
        }
        const u32 low = std::max(node.low, first_chunk);
        const u32 high = std::min(node.high, end_chunk);
        if (run_count != 0 && (runs[run_count - 1][1] == low || run_count == MaxRuns)) {
            // The next chunks, or with no room for a run, the chunks between too.
            runs[run_count - 1][1] = high;
        } else {
            runs[run_count++] = {low, high};
        }
    }
    if (run_count == 0) {
        return true;
    }
    // Past the cascade's room for runs, one command draws from the first run to the last.
    u32& extra = caster_runs[c][0];
    if (extra + run_count - 1 > room.casters) {
        runs[0][1] = runs[run_count - 1][1];
        run_count = 1;
    }
    extra += run_count - 1;
    for (u32 run = 0; run < run_count; run++) {
        const u32 start = std::max(first, runs[run][0] * Meshes::ChunkIndices);
        const u32 end = std::min(first + count, runs[run][1] * Meshes::ChunkIndices);
        AddCasterRange(c, list, mesh, start, end - start, caster, simpler);
    }
    return true;
}

void Writer::AddSkin(VAddr record) {
    const VAddr vertex_buffer = Load<VAddr>(record + SkinOutput);
    const VAddr shape = Load<VAddr>(record + SkinShape);
    const VAddr constants = Load<VAddr>(record + SkinConstants);
    const VAddr palette = Load<VAddr>(record + SkinPalette);
    const u32 bones = Load<u32>(record + SkinBones);
    if (vertex_buffer == 0 || shape == 0 || constants == 0 || palette == 0 || bones == 0 ||
        Load<VAddr>(record + SkinSource) != shape + ShapeVertexBuffer) {
        header.dropped_skins++;
        return;
    }
    if (header.skin_jobs == room.skin_jobs) {
        header.dropped_skins++;
        past_room.skin_jobs++;
        return;
    }
    const Meshes::Mesh* mesh = Meshes::Get(shape);
    const auto [vertices, stride, normal, tangent] = Load<std::array<u32, 4>>(constants);
    if (mesh == nullptr || mesh->skin == 0 || mesh->position != SkinPosition ||
        Load<VAddr>(record + SkinStream) != Load<VAddr>(shape + ShapeSkin) + SkinVertexBuffer ||
        stride != mesh->stride || u64{vertices} * stride > mesh->vertex_bytes || normal % 4 != 0 ||
        tangent % 4 != 0 || normal + 4 > stride || tangent + 8 > stride) {
        header.dropped_skins++;
        return;
    }
    const u64 output = Deformers::Get(vertex_buffer, shape, *mesh, frame).vertices;
    const u64 palette_address = output != 0 ? CopyPalette(palette, bones) : 0;
    if (palette_address == 0) {
        header.dropped_skins++;
        return;
    }
    skin_jobs[header.skin_jobs++] = {
        .source = mesh->vertices,
        .destination = output,
        .skin = mesh->skin,
        .palette = palette_address,
        .bones = bones,
        .vertices = vertices,
        .stride = stride,
        .normal = normal,
        .tangent = tangent,
    };
    header.skin_groups =
        std::max(header.skin_groups, (vertices + SkinGroupSize - 1) / SkinGroupSize);
}

void Writer::AddSoftBody(VAddr record, const GridConstants& grid) {
    const VAddr vertex_buffer = Load<VAddr>(record + SoftBodyOutput);
    const VAddr shape = Load<VAddr>(record + SoftBodyShape);
    const VAddr simulate = Load<VAddr>(record + SoftBodySimulate);
    const VAddr constants = simulate != 0 ? simulate : Load<VAddr>(record + SoftBodyReset);
    const VAddr write = Load<VAddr>(record + SoftBodyWrite);
    if (vertex_buffer == 0 || shape == 0 || constants == 0 || write == 0) {
        DropSoftBody(Scene::SoftBodyDrop::Record);
        return;
    }
    if (header.soft_body_jobs == room.soft_body_jobs) {
        DropSoftBody(Scene::SoftBodyDrop::JobCap);
        past_room.soft_body_jobs++;
        return;
    }
    const Meshes::Mesh* mesh = Meshes::Get(shape);
    if (mesh == nullptr) {
        DropSoftBody(Scene::SoftBodyDrop::Mesh);
        return;
    }
    const VAddr object = Load<VAddr>(shape + ShapeSoftBody);
    const bool skinned = Load<VAddr>(record + SoftBodyPalette) != 0;
    if (object == 0 || mesh->particles == 0 || mesh->position != SkinPosition ||
        mesh->stride < MinSoftBodyStride ||
        Load<VAddr>(record + SoftBodyParticles) != object + ObjectParticles ||
        Load<VAddr>(record + SoftBodyConstraints) != object + ObjectConstraints ||
        Load<VAddr>(record + SoftBodyMap) != object + ObjectMap ||
        (!skinned && Load<VAddr>(record + SoftBodySource) != shape + ShapeVertexBuffer)) {
        DropSoftBody(Scene::SoftBodyDrop::Record);
        return;
    }
    Scene::SoftBodyJob job{.reset = simulate == 0};
    LoadBytes(job.constants, constants, (job.reset ? ResetWords : SimulateWords) * 4);
    LoadBytes(job.write, write, WriteWords * 4);
    const u32 particles = job.constants[job.reset ? ResetParticles : SimulateParticles];
    const u32 stride = job.constants[job.reset ? ResetStride : SimulateStride];
    const u32 vertices = job.write[WriteVertices];
    if (particles != mesh->particle_count || stride != mesh->stride ||
        job.write[WriteStride] != stride || u64{vertices} * stride > mesh->vertex_bytes ||
        (!job.reset && job.constants[SimulateIterations] > MaxIterations)) {
        DropSoftBody(Scene::SoftBodyDrop::Constants);
        return;
    }
    const Deformers::Copy copy = Deformers::Get(vertex_buffer, shape, *mesh, frame);
    if (copy.state == 0) {
        DropSoftBody(Scene::SoftBodyDrop::Copy);
        return;
    }
    if (!job.reset) {
        std::memcpy(&job.constants[SimulateGrid], grid.matrix.data(), sizeof(grid.matrix));
        job.constants[SimulateSpheres] = grid.spheres;
        std::memcpy(&job.constants[SimulateFade], grid.fade.data(), sizeof(grid.fade));
        job.constants[SimulateDrag] = std::bit_cast<u32>(SoftBodyDrag);
        job.constants[SimulateStep] = std::bit_cast<u32>(SoftBodyStep);
    }
    job.skinned = skinned ? copy.vertices : mesh->vertices;
    job.particles = mesh->particles;
    job.constraints = mesh->constraints;
    job.map = mesh->particle_map;
    job.state = copy.state;
    job.destination = copy.vertices;
    std::memcpy(&soft_body_jobs[header.soft_body_jobs++], &job, sizeof(job));
    header.soft_body_groups =
        std::max(header.soft_body_groups, (particles + SoftBodyGroupSize - 1) / SoftBodyGroupSize);
    header.write_groups =
        std::max(header.write_groups, (vertices + SoftBodyGroupSize - 1) / SoftBodyGroupSize);
}

void Writer::AddWorldUnit(const WorldUnit& unit) {
    if (g_world_adding != frame) {
        g_world_adding = frame;
        g_world_unit_count[g_world_side] = 0;
    }
    u32& count = g_world_unit_count[g_world_side];
    if (count < g_world_units[g_world_side].size()) {
        g_world_units[g_world_side][count++] = unit;
    }
}

void Writer::AddMovingDraws(VAddr view) {
    constexpr float Moved = 1e-3f;
    constexpr float Farthest = 2.0f;
    constexpr float NearestBox = 1.0f;
    if (!Velocity::CharacterMotion()) {
        return;
    }
    if (g_world_adding != frame) {
        g_world_adding = frame;
        g_world_unit_count[g_world_side] = 0;
    }
    const u32 side = g_world_side;
    const u32 last = side ^ 1;
    const auto view_inverse = Load<Matrix>(view + ViewInverse);
    const u32 count = g_world_unit_count[side];
    const auto keys = g_world_keys[last].begin();
    const auto keys_end = keys + (g_world_frame + 1 == frame ? g_world_unit_count[last] : 0);
    for (u32 u = 0; u < count; u++) {
        WorldUnit& unit = g_world_units[side][u];
        const auto world_view = Load<Matrix>(unit.constants);
        for (u32 j = 0; j < 3; j++) {
            const float a = view_inverse[j];
            const float b = view_inverse[4 + j];
            const float c = view_inverse[8 + j];
            unit.place[j] =
                world_view[12] * a + world_view[13] * b + world_view[14] * c + view_inverse[12 + j];
            unit.place[3 + j] = world_view[0] * a + world_view[1] * b + world_view[2] * c;
            unit.place[6 + j] = world_view[4] * a + world_view[5] * b + world_view[6] * c;
        }
        unit.world_view_projection = Load<Matrix>(unit.constants + MatrixBytes);
        ReverseDepth(unit.world_view_projection);
        // The nearest of the last frame's units of the mesh and part, outward from the one
        // with the nearest x.
        const auto [first, past] =
            std::equal_range(keys, keys_end, WorldKey{.mesh = unit.mesh, .part = unit.part},
                             [](const WorldKey& a, const WorldKey& b) {
                                 return std::pair{a.mesh, a.part} < std::pair{b.mesh, b.part};
                             });
        const auto start = std::lower_bound(first, past, unit.place[0],
                                            [](const WorldKey& key, float x) { return key.x < x; });
        const WorldUnit* nearest = nullptr;
        float nearest_distance = std::numeric_limits<float>::infinity();
        const auto try_key = [&](const WorldKey& key) {
            const float dx = key.x - unit.place[0];
            if (dx * dx >= nearest_distance) {
                return false;
            }
            const WorldUnit& other = g_world_units[last][key.unit];
            float distance = 0.0f;
            for (u32 j = 0; j < 3; j++) {
                distance += (other.place[j] - unit.place[j]) * (other.place[j] - unit.place[j]);
            }
            if (distance < nearest_distance) {
                nearest = &other;
                nearest_distance = distance;
            }
            return true;
        };
        for (auto key = start; key != past && try_key(*key); key++) {
        }
        for (auto key = start; key != first && try_key(*(key - 1)); key--) {
        }
        if (nearest == nullptr || nearest_distance > Farthest * Farthest) {
            continue;
        }
        float turned = 0.0f;
        for (u32 j = 3; j < 9; j++) {
            turned += (nearest->place[j] - unit.place[j]) * (nearest->place[j] - unit.place[j]);
        }
        const float scale =
            std::sqrt(std::max(unit.place[3] * unit.place[3] + unit.place[4] * unit.place[4] +
                                   unit.place[5] * unit.place[5],
                               unit.place[6] * unit.place[6] + unit.place[7] * unit.place[7] +
                                   unit.place[8] * unit.place[8]));
        const float eye = std::hypot(world_view[12], world_view[13], world_view[14]);
        const float box_distance = std::max(eye - unit.radius * scale, NearestBox);
        if (std::sqrt(nearest_distance) + std::sqrt(turned) * unit.radius <= Moved * box_distance) {
            continue;
        }
        if (header.draws == room.draws) {
            past_room.draws++;
            continue;
        }
        const u32 i = header.draws++;
        Scene::Draw& draw = draws[i];
        std::memcpy(draw.world_view, nearest->world_view_projection.data(), MatrixBytes);
        std::memcpy(draw.world_view_projection, unit.world_view_projection.data(), MatrixBytes);
        std::memcpy(draw.color_scale, NoScale.data(), sizeof(draw.color_scale));
        std::memcpy(draw.texcoord_transform, NoTransform.data(), sizeof(draw.texcoord_transform));
        draw.vertices = unit.vertices;
        draw.stride = unit.stride;
        draw.position = unit.position;
        draw.texcoord = 0;
        draw.texture = 0;
        draw.skin = unit.skin;
        draw.palette = unit.palette;
        draw.bones = unit.bones;
        draw.decal = 0;
        draw.normal = 0;
        draw.tangent = 0;
        draw.vertex_color = 0;
        draw.material = 0;
        AddDrawCommand(Scene::DrawList::Moving, unit.first_index, unit.count, i, 0, 0);
    }
    // The next frame finds its draws among this frame's.
    for (u32 u = 0; u < count; u++) {
        const WorldUnit& unit = g_world_units[side][u];
        g_world_keys[side][u] = {
            .mesh = unit.mesh, .part = unit.part, .unit = u, .x = unit.place[0]};
    }
    std::sort(g_world_keys[side].begin(), g_world_keys[side].begin() + count, ByWorldKey);
    g_world_frame = frame;
    g_world_side = last;
}

void Writer::ReverseDepth(Matrix& m) const {
    for (u32 row = 0; row < 4; row++) {
        const double w = m[row * 4 + 3];
        m[row * 4 + 2] =
            static_cast<float>(depth_from_w ? depth_scale * w + (row == 3 ? depth_offset : 0.0)
                                            : 0.5 * (w - m[row * 4 + 2]));
    }
}

u32 Writer::AddDecal(VAddr constants, VAddr pixel_constants, VAddr object) {
    if (object == 0) {
        return 0;
    }
    const auto scales = Load<std::array<float, 6>>(constants + DecalScales);
    if (std::ranges::all_of(scales, [](float scale) { return scale == 0.0f; })) {
        return 0;
    }
    const u32 texture = Textures::Get(object);
    if (texture == 0) {
        return 0;
    }
    if (header.decals == room.characters) {
        header.dropped_decals++;
        return 0;
    }
    Scene::Decal& decal = decals[header.decals];
    LoadBytes(&decal, constants + DecalPositions, DecalConstantBytes);
    decal.texture = texture;
    decal.color_alpha = Load<u32>(pixel_constants + AlphaStepFlag) == 0 ? 1 : 0;
    LoadBytes(decal.gradation, pixel_constants + GradationColor, sizeof(decal.gradation));
    return ++header.decals;
}

u32 Writer::AddMainMaterial(VAddr item, u32 flags, VAddr vertex_constants, VAddr pixel_constants,
                            const Meshes::Mesh& mesh) {
    if (header.materials == room.materials) {
        header.dropped_materials++;
        past_room.materials++;
        return 0;
    }
    const auto handle = [item](u64 field) { return Textures::Get(Load<VAddr>(item + field)); };
    const bool layered = mesh.vertex_color != 0;
    Scene::Material& out = materials[header.materials];
    LoadBytes(&out, pixel_constants, MainPixelConstantBytes);
    LoadBytes(out.gradation_low, vertex_constants + MainGradation,
              sizeof(out.gradation_low) + sizeof(out.gradation_high));
    const u32 normal_map = mesh.tangent != 0 ? handle(MainNormalMap) : 0;
    out.normal_map = normal_map;
    out.layered_color = layered ? handle(MainLayeredColor) : 0;
    out.layered_normal = layered && mesh.tangent != 0 ? handle(MainLayeredNormal) : 0;
    out.mask = handle(MainMask);
    out.hatching = (flags & MainFlagNoHatching) == 0 ? hatching : 0;
    const auto constant = [pixel_constants](u64 field) {
        return Load<float>(pixel_constants + field);
    };
    const bool parallax =
        normal_map != 0 &&
        (constant(offsetof(Scene::Material, parallax)) != 0.0f ||
         (layered && constant(offsetof(Scene::Material, layered_parallax)) != 0.0f));
    material_flags = (layered ? Scene::MaterialLayered : 0) |
                     ((flags & MainFlagGradation) != 0 ? Scene::MaterialGradation : 0) |
                     ((flags & MainFlagCull) == 0 ? Scene::MaterialTwoSided : 0) |
                     (parallax ? Scene::MaterialParallax : 0);
    out.flags = material_flags;
    return ++header.materials;
}

u32 Writer::AddLayers(VAddr item, VAddr vertex_constants, VAddr pixel_constants) {
    if (header.materials == room.materials || header.layer_materials == room.layer_materials) {
        header.dropped_materials++;
        past_room.materials += header.materials == room.materials ? 1 : 0;
        past_room.layer_materials += header.layer_materials == room.layer_materials ? 1 : 0;
        return 0;
    }
    const auto handles = [item](u64 first, u32(&out)[4]) {
        for (u32 layer = 0; layer < 4; layer++) {
            out[layer] = Textures::Get(Load<VAddr>(item + first + layer * sizeof(VAddr)));
        }
    };
    Scene::LayerMaterial& layers = layer_materials[header.layer_materials];
    LoadBytes(layers.pixel_constants, pixel_constants, sizeof(layers.pixel_constants));
    handles(LayerColorMaps, layers.color_maps);
    handles(LayerNormalMaps, layers.normal_maps);
    const bool parallax = Textures::Get(Load<VAddr>(item + LayerNormalMaps)) != 0;
    Scene::Material& out = materials[header.materials];
    LoadBytes(out.gradation_low, vertex_constants + MainGradation,
              sizeof(out.gradation_low) + sizeof(out.gradation_high));
    out.hatching = (Load<u32>(item + MainFlags) & MainFlagNoHatching) == 0 ? hatching : 0;
    material_flags = Scene::MaterialLayers | (parallax ? Scene::MaterialParallax : 0);
    out.flags = material_flags;
    out.layer_material = header.layer_materials++;
    return ++header.materials;
}

u32 Writer::AddGem(VAddr item, VAddr pixel_constants) {
    if (header.materials == room.materials || header.layer_materials == room.layer_materials) {
        header.dropped_materials++;
        past_room.materials += header.materials == room.materials ? 1 : 0;
        past_room.layer_materials += header.layer_materials == room.layer_materials ? 1 : 0;
        return 0;
    }
    const auto handle = [item](u64 field) { return Textures::Get(Load<VAddr>(item + field)); };
    Scene::LayerMaterial& gem = layer_materials[header.layer_materials];
    LoadBytes(gem.pixel_constants, pixel_constants, GemPixelBytes);
    gem.color_maps[0] = handle(GemColorMap);
    gem.normal_maps[0] = handle(GemNormalMap);
    Scene::Material& out = materials[header.materials];
    material_flags = Scene::MaterialGem;
    out.flags = material_flags;
    out.layer_material = header.layer_materials++;
    return ++header.materials;
}

u32 Writer::AddRooms(VAddr item, VAddr vertex_constants, VAddr pixel_constants) {
    if (header.materials == room.materials || header.layer_materials == room.layer_materials) {
        header.dropped_materials++;
        past_room.materials += header.materials == room.materials ? 1 : 0;
        past_room.layer_materials += header.layer_materials == room.layer_materials ? 1 : 0;
        return 0;
    }
    const auto handle = [item](u64 field) { return Textures::Get(Load<VAddr>(item + field)); };
    Scene::LayerMaterial& rooms = layer_materials[header.layer_materials];
    LoadBytes(rooms.pixel_constants, pixel_constants, RoomsPixelBytes);
    LoadBytes(rooms.pixel_constants + RoomsPixelBytes / sizeof(u32), vertex_constants + RoomsEye,
              4 * sizeof(float));
    rooms.color_maps[0] = handle(RoomsPlaneMap);
    rooms.normal_maps[0] = handle(RoomsNormalMap);
    rooms.normal_maps[1] = Textures::GetCube(Load<VAddr>(item + RoomsCubeMap));
    Scene::Material& out = materials[header.materials];
    material_flags = Scene::MaterialRooms;
    out.flags = material_flags;
    out.layer_material = header.layer_materials++;
    return ++header.materials;
}

std::pair<u32, u32> Writer::ClipHistory(VAddr mesh_key, u32 part, const Meshes::Mesh& mesh,
                                        const Skin& skin, VAddr vertex_constants,
                                        VAddr pixel_constants) {
    const auto world_view = Load<Matrix>(vertex_constants);
    std::array<float, 3> position{world_view[12], world_view[13], world_view[14]};
    if (pixel_constants != 0) {
        const auto view_inverse = Load<Matrix>(pixel_constants);
        for (u32 j = 0; j < 3; j++) {
            position[j] = world_view[12] * view_inverse[j] + world_view[13] * view_inverse[4 + j] +
                          world_view[14] * view_inverse[8 + j] + view_inverse[12 + j];
        }
    }
    return ClipPlace(
        {
            .mesh = mesh_key,
            .part = part,
            .position = position,
            .character = header.characters,
            .bones = skin.bones,
            .palette = skin.source,
            .palette_address = skin.palette,
            .world_view_projection = Load<Matrix>(vertex_constants + MatrixBytes),
        },
        mesh);
}

std::pair<u32, u32> Writer::ClipPlace(ClipUnit unit, const Meshes::Mesh& mesh) {
    if (g_clip_frame != frame) {
        g_clip_side ^= 1;
        const u32 last = g_clip_side ^ 1;
        // Only the frame just before is the last frame.
        if (g_clip_frame + 1 != frame) {
            g_clip_unit_count[last] = 0;
        }
        std::sort(g_clip_units[last].begin(), g_clip_units[last].begin() + g_clip_unit_count[last],
                  ByMesh);
        g_clip_unit_count[g_clip_side] = 0;
        g_clip_vertices = 0;
        g_past_clip_vertices = 0;
        g_clip_frame = frame;
    }
    ClipUnit* nearest = nullptr;
    if (unit.character == NoClipCharacter) {
        const u32 last = g_clip_side ^ 1;
        const auto begin = g_clip_units[last].begin();
        const auto [first, past] =
            std::equal_range(begin, begin + g_clip_unit_count[last], unit, ByMesh);
        float nearest_distance = std::numeric_limits<float>::infinity();
        for (auto other = first; other != past; other++) {
            const float distance = DistanceSquared(other->position, unit.position);
            if (!other->taken && distance < nearest_distance) {
                nearest = &*other;
                nearest_distance = distance;
            }
        }
        if (nearest_distance > AlikeFarthest * AlikeFarthest) {
            nearest = nullptr;
        }
    }
    u32 last_history = Scene::NoClipHistory;
    if (nearest != nullptr) {
        nearest->taken = true;
        last_history = nearest->history;
    }
    // A draw past the history's room keeps none, and the history grows for the next frames.
    // The frame's units are at most its Character and enemy records.
    const u32 vertices = mesh.vertex_bytes / mesh.stride;
    if (vertices > Velocity::ClipRoom() - g_clip_vertices) {
        g_past_clip_vertices += vertices;
        return {Scene::NoClipHistory, last_history};
    }
    unit.history = g_clip_vertices;
    unit.unmatched = nearest == nullptr;
    g_clip_vertices += vertices;
    g_clip_units[g_clip_side][g_clip_unit_count[g_clip_side]++] = unit;
    return {unit.history, last_history};
}

u32 Writer::AddCharacter(VAddr item, VAddr vertex_constants, VAddr pixel_constants, bool glow,
                         std::pair<u32, u32> clip) {
    const auto handle = [item](u64 field) { return Textures::Get(Load<VAddr>(item + field)); };
    Scene::Character& out = characters[header.characters];
    LoadBytes(out.pixel_constants, pixel_constants, sizeof(out.pixel_constants));
    LoadBytes(out.bend_position, vertex_constants + CharacterBendPosition,
              sizeof(out.bend_position));
    out.bend_range = Load<float>(vertex_constants + CharacterBend);
    out.bend_bias = Load<float>(vertex_constants + CharacterBend + 4);
    out.normal_map = handle(CharacterNormalMap);
    out.reflection = handle(CharacterReflection);
    out.detail = handle(CharacterDetail);
    // The glow's callback takes it as the blend constant.
    out.glow = glow ? Linear(Load<float>(item + CharacterGlow)) : 1.0f;
    out.clip_history = clip.first;
    out.last_clip_history = clip.second;
    return ++header.characters;
}

u32 Writer::AddInterior(VAddr item, VAddr pixel_constants, std::pair<u32, u32> clip) {
    const auto cube = [item](u64 field) { return Textures::GetCube(Load<VAddr>(item + field)); };
    Scene::Character& out = characters[header.characters];
    LoadBytes(out.pixel_constants, pixel_constants, InteriorPixelBytes);
    out.bend_bias = 0.0f;
    out.normal_map = cube(InteriorCube0);
    out.reflection = cube(InteriorCube1);
    out.clip_history = clip.first;
    out.last_clip_history = clip.second;
    return ++header.characters;
}

u32 Writer::AddLambert(VAddr vertex_constants, VAddr pixel_constants) {
    Scene::Character& out = characters[header.characters];
    LoadBytes(out.pixel_constants, pixel_constants, LambertPixelBytes);
    LoadBytes(out.pixel_constants + LambertPixelBytes / sizeof(u32), vertex_constants + MatrixBytes,
              Scene::Cascades * MatrixBytes);
    return ++header.characters;
}

u32 Writer::ScreenTexture(VAddr object, bool refresh) {
    if (object == 0 || Load<VAddr>(object + TextureObjectMemory) == 0 ||
        Load<s32>(object + TextureObjectSharpType) >= 0) {
        return 0;
    }
    bool dynamic = false;
    const u32 handle =
        Textures::GetBySharp(reinterpret_cast<const u32*>(object + TextureObjectSharp), dynamic);
    const auto listed = g_dynamic_textures.begin() + header.dynamic_textures;
    if (refresh && handle != 0 && dynamic &&
        std::find(g_dynamic_textures.begin(), listed, handle) == listed) {
        if (header.dynamic_textures == room.dynamic_textures) {
            past_room.dynamic_textures++;
        } else {
            g_dynamic_textures[header.dynamic_textures++] = handle;
        }
    }
    return handle;
}

VAddr Writer::VisionScreenObject(VAddr item) {
    const VAddr source = Load<VAddr>(item + VisionSource);
    const VAddr player = source != 0 ? Load<VAddr>(source) : 0;
    if (player != 0 && Load<u8>(player + PlayerReady) != 0) {
        const VAddr frame = Load<VAddr>(player + PlayerTexture);
        if (frame != 0) {
            return frame;
        }
    }
    return Load<VAddr>(item + VisionScreen);
}

u32 Writer::AddVision(VAddr item, VAddr pixel_constants, VAddr screen, bool glow) {
    const auto pick = [item](u64 field, u64 next) {
        const VAddr replacement = Load<VAddr>(item + next);
        return replacement != 0 ? replacement : Load<VAddr>(item + field);
    };
    const VAddr damage = pick(VisionDamage, VisionDamageNext);
    const VAddr overlay = pick(VisionOverlay, VisionOverlayNext);
    auto words = Load<std::array<float, VisionPixelBytes / sizeof(float)>>(pixel_constants);
    const float width = screen != 0 ? Load<u16>(screen + TextureObjectWidth) : 1.0f;
    const float height = screen != 0 ? Load<u16>(screen + TextureObjectHeight) : 1.0f;
    words[0] = static_cast<float>(1.0 / width);
    words[1] = width;
    std::fill(words.begin() + 4, words.begin() + 8, 0.0f);
    if (overlay != 0) {
        // The overlay scrolls with the item's time and spans the movie's luma rows.
        const auto scroll =
            Load<std::array<float, 2>>(MemoryPatcher::g_eboot_address + VisionScroll);
        const double time = Load<double>(item + VisionTime);
        const double x = static_cast<double>(scroll[0] * (1.0f / width)) * time;
        const double y = static_cast<double>(scroll[1] * (1.0f / height)) * time;
        words[4] = static_cast<float>(x - std::floor(x));
        words[5] = static_cast<float>(y - std::floor(y));
        words[6] = width / static_cast<float>(Load<u16>(overlay + TextureObjectWidth));
        words[7] =
            height * 0.6666667f / static_cast<float>(Load<u16>(overlay + TextureObjectHeight));
    }
    words[VisionGlowWord] = glow ? Linear(Load<float>(item + VisionGlow)) : 1.0f;
    Scene::Character& out = characters[header.characters];
    std::memcpy(out.pixel_constants, words.data(), VisionPixelBytes);
    out.bend_bias = 0.0f;
    out.normal_map = ScreenTexture(damage, false);
    out.reflection = ScreenTexture(overlay, false);
    return ++header.characters;
}

u64 Writer::CopyPalette(VAddr palette, u32 bones) {
    KnownPalette& known =
        g_known_palettes[((palette ^ bones) * 0x9e3779b97f4a7c15ull) >> (64 - KnownPaletteBits)];
    if (known.palette != palette || known.bones != bones || known.frame != g_known_frame) {
        // A bone of zeros follows, for the programs' bones past the palette (scene.glsl's BoneRow).
        const u32 rows = (bones + 1) * 3;
        if (header.palette_rows + rows > room.palette_rows) {
            // Address 0 marks the frame's palettes that found no room: their users after the
            // first add nothing to the room the frame wants.
            past_room.palette_rows += rows;
            known = {palette, bones, g_known_frame, 0};
            return 0;
        }
        u8* const copy = palettes + u64{header.palette_rows} * 16;
        LoadBytes(copy, palette, bones * BoneBytes);
        std::memset(copy + bones * BoneBytes, 0, BoneBytes);
        known = {palette, bones, g_known_frame, palettes_address + u64{header.palette_rows} * 16};
        header.palette_rows += rows;
    }
    return known.address;
}

u64 Writer::Blended(const Skin& skin, const Meshes::Mesh& mesh, u64 vertices) {
    if (skin.bones == 0 || blended == 0 || mesh.stride == 0) {
        return 0;
    }
    KnownBlend& known = KnownBlendOf(skin.stream, skin.palette);
    if (known.skin == skin.stream && known.palette == skin.palette &&
        known.frame == g_known_frame) {
        return known.address;
    }
    const u32 count = std::min(mesh.vertex_bytes / mesh.stride, mesh.skin_bytes / 16);
    const u32 groups = (count + Scene::BlendGroupVertices - 1) / Scene::BlendGroupVertices;
    const u32 held = groups * Scene::BlendGroupVertices;
    u64 address = 0;
    if (header.blend_jobs < room.blend_jobs &&
        held <= room.blended_vertices - header.blended_vertices) {
        std::fill_n(blend_groups + header.blended_vertices / Scene::BlendGroupVertices, groups,
                    header.blend_jobs);
        blend_jobs[header.blend_jobs++] = {
            .vertices = vertices,
            .skin = skin.stream,
            .palette = skin.palette,
            .bones = skin.bones,
            .stride = mesh.stride,
            .position = mesh.position,
            .normal = mesh.normal,
            .tangent = mesh.tangent,
            .count = count,
            .first = header.blended_vertices,
        };
        address = blended + u64{header.blended_vertices} * Scene::BlendedVertexBytes;
        header.blended_vertices += held;
    } else {
        header.dropped_blends++;
        past_room.blend_jobs += header.blend_jobs == room.blend_jobs ? 1 : 0;
        past_room.blended_vertices +=
            held > room.blended_vertices - header.blended_vertices ? held : 0;
    }
    known = {skin.stream, skin.palette, g_known_frame, address};
    return address;
}

void Writer::ShareBlends() {
    for (const SkinnedRecord& record : g_skinned_records) {
        const KnownBlend& known = KnownBlendOf(record.skin, record.palette);
        if (known.skin != record.skin || known.palette != record.palette ||
            known.frame != g_known_frame || known.address == 0) {
            continue;
        }
        if (record.caster) {
            Scene::Caster& caster = casters[record.index];
            caster.vertices = known.address;
            caster.stride = Scene::BlendedVertexBytes;
            caster.position = PositionFloat << 8;
            caster.bones = 0;
        } else {
            draws[record.index].blended = known.address;
        }
    }
}

bool Writer::ReadSkin(VAddr item, VAddr shape, const Meshes::Mesh& mesh, Skin& skin) {
    const VAddr stream = Load<VAddr>(item + ItemSkin);
    if (mesh.skin == 0 && stream == 0) {
        skin = {};
        return true;
    }
    const u32 bones = Load<u16>(item + ItemBones);
    const VAddr palette = Load<VAddr>(item + ItemPalette);
    if (mesh.skin == 0 || stream != Load<VAddr>(shape + ShapeSkin) + SkinVertexBuffer ||
        bones == 0 || palette == 0) {
        return false;
    }
    const u64 address = CopyPalette(palette, bones);
    if (address == 0) {
        return false;
    }
    skin = {.stream = mesh.skin, .palette = address, .bones = bones, .source = palette};
    return true;
}

bool Writer::IsBranchMesh(const Meshes::Mesh& mesh) {
    return mesh.stride == BranchVertexBytes && (mesh.position & 0xff) == 0 &&
           (mesh.position >> 8) != PositionHalfFloat;
}

Deformers::Copy Writer::BranchCopy(VAddr vertex_buffer, VAddr shape, const Meshes::Mesh& mesh) {
    return Deformers::Get(vertex_buffer, shape, mesh, frame,
                          mesh.vertex_bytes / mesh.stride / PatchVertices * BranchStateBytes);
}

bool Writer::ReadBranchItem(VAddr item, u64 count_field, const Meshes::Mesh*& mesh, u64& address,
                            u32& vertices, u32& texture) {
    const VAddr index_buffer = Load<VAddr>(item + ItemIndexBuffer);
    const VAddr object = Load<VAddr>(item + LeafTexture);
    vertices = Load<u32>(item + count_field) / PatchVertices * PatchVertices;
    if (index_buffer == 0 || object == 0 || vertices == 0) {
        return false;
    }
    const VAddr shape = index_buffer - ShapeIndexBuffer;
    mesh = Meshes::Get(shape);
    if (mesh == nullptr || mesh->stride == 0 || vertices > mesh->vertex_bytes / mesh->stride) {
        return false;
    }
    texture = Textures::Get(object);
    if (texture == 0) {
        return false;
    }
    address = mesh->vertices;
    const VAddr vertex_buffer = Load<VAddr>(item + ItemVertexBuffer);
    if (vertex_buffer != 0 && vertex_buffer != shape + ShapeVertexBuffer) {
        const u64 copy = BranchCopy(vertex_buffer, shape, *mesh).vertices;
        address = copy != 0 ? copy : address;
    }
    return true;
}

} // namespace Gr2Port::Capture
