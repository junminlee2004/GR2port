// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <span>
#include <utility>

#include "common/types.h"
#include "graphics/gr2port/capture_boxes.h"
#include "graphics/gr2port/capture_layout.h"
#include "graphics/gr2port/capture_math.h"
#include "graphics/gr2port/deformers.h"
#include "graphics/gr2port/meshes.h"
#include "graphics/gr2port/scene.h"

// The writer of a frame's draws, which the capture hands the items of the game's view.
namespace Gr2Port::Capture {

/// Starts the capture of a frame: takes its scale and the number that marks its copies.
void StartFrame(u64 frame);

/// The scale the frame being captured draws its scene at (DynamicResolution).
float FrameScale();

/// Counts the vertices that the frame's draws take in the clip history, and those past its room.
void CountClipVertices(u64 frame, Scene::Header& header);

/// The size the scene draws at for the game's target size, which the upscaler and Dynamic
/// Resolution make smaller: the width, the height and their inverses.
std::array<float, 4> RenderSize(float width, float height);

/// The item a sort key of the view names, in the view's item pool.
inline VAddr KeyItem(VAddr items, u32 key) {
    return items + (static_cast<u64>(key & ItemKeyOffsetMask) << ItemKeyOffsetShift);
}

/// The most items a list of the view holds: as many as its pool does.
s32 ListBound(VAddr view);

/// The view's point lights that the packet holds and the programs count.
u32 PointLightCount(VAddr view);

/// A metaball item and its sphere, which its neighbours' draws read.
struct MetaballSphereOf {
    VAddr item;
    std::array<float, 4> sphere;
};

/// The simulate constants the game's SoftBody pass sets after the capture: the view's clip matrix
/// with z over GridFar + ViewGridNear, the sphere count and the depth fade.
struct GridConstants {
    std::array<float, 16> matrix;
    u32 spheres;
    std::array<float, 2> fade;
};

/// What the game's Decal pass multiplies a decal's box by.
struct DecalView {
    Matrix view;
    Matrix inverse_view;
    Matrix projection;
};

/// What the game's grass pass sets on its draw thread after the capture: the view and clip matrices
/// that a grass instance's constants multiply, and the clip depth's scale to the effector grid.
struct GrassView {
    Matrix view;
    Matrix view_projection;
    float cluster_scale;
    float time_step;
};

// A draw as the clip history and the search for moving world draws keep it.
struct ClipUnit;
struct WorldUnit;

/// Writes the draws of a packet. The packet's memory is write-combined, where reads are slow: the
/// writer only stores to it, each record's fields in order, and counts in its own members.
class Writer {
public:
    /// packet is at address on the GPU, with room; frame is the capture's, which began at start.
    Writer(u8* packet, u64 address, const Scene::Room& room, u64 frame,
           std::chrono::steady_clock::time_point start);

    // The counts of the packet's room the frame took.
    Scene::Room Used() const;

    // The items that found no room in the packet, in each count.
    const Scene::Room& PastRoom() const {
        return past_room;
    }

    // Ends a part of the capture's time.
    void EndPart(Scene::CapturePart part);

    // Finds the frame's Character list draws among the last frame's units of their mesh and part.
    // The nearest pairs go first, so a draw that just appeared takes no place of one still drawn.
    // Runs once the frame's Character list is written.
    void MatchCharacterClips();

    // An unmatched skinned draw, as when the game swaps a face for another shape, takes over from
    // the nearest free unit of the last frame with its part and bones. The packet's palette rows
    // take that unit's world-view-projection and its palette, which the game's ring still holds,
    // and the Character points at them with ClipSwap. Runs once the Character list is written.
    void TakeSwappedClips();

    // Copies count records of list to the packet at offset.
    template <typename T>
    void Copy(u64 offset, const T* list, u64 count) {
        std::memcpy(packet + offset, list, count * sizeof(T));
    }

    // Writes the frame's commands to the packet.
    void CopyCommands();

    void SetCascades(u32 mask) {
        header.cascades = mask;
    }

    void SetSpheres(u32 count) {
        header.spheres = count;
    }

    void SetBranchTiming(const Scene::BranchTiming& timing) {
        header.branch_timing = timing;
    }

    void SetHatching(u32 handle) {
        hatching = handle;
    }

    /// The view's projection, from which world and Lambert draws take their reversed depth.
    void SetProjection(const Matrix& projection);

    void SetSky(u32 cube, const std::array<float, 3>& background);

    void SetDepthBias(u32 cascade, float constant, float slope);

    // Keeps the side planes of a cascade's view-projection for a caster table: matrix as the
    // shader multiplies it, clip = matrix * world.
    void SetCasterClip(u32 cascade, u32 table, const float* matrix);

    const Scene::Header& Header() const {
        return header;
    }

    void Add(VAddr item, const Category& category);

    // step is the depth step of a world draw's command, and rounded its vertex_offset.
    void AddDrawCommand(Scene::DrawList list, u32 first_index, u32 count, u32 draw, u32 step,
                        u32 rounded);

    // Writes a world draw's commands: the runs of its mesh's chunks that are not wholly past one
    // of the view's six clip planes, by CascadesHolding's margin; no pipeline clamps depth. False,
    // with nothing written, when the mesh's box has no bounds.
    bool AddViewChunks(Scene::DrawList list, const float* world_view_projection,
                       const Meshes::Mesh& mesh, u32 first, u32 count, u32 draw);

    // A G2_CH_Contour item: the mesh's adjacency indices with the item's constants.
    void AddContour(VAddr item);

    // After the outlines: the characters' draws and opaque casters whose instance has blended
    // vertices read them instead of blending its bones again.
    void ShareBlends();

    // The items of the game's sorted lists, in the order it draws them: by id, group and falling
    // depth, the entries of an id keeping to the least depth so far, then by falling depth.
    void AddEffects(VAddr view);

    // The cube of the heaviest of the view's skies, which the program reflects, or 0.
    static u32 ReflectionCubeOf(VAddr view);

    // A G2_BG_Water item.
    void AddWater(VAddr item, VAddr view);

    // A G2_BG_Metaball item, given the spheres of all the frame's metaball items.
    void AddMetaball(VAddr item, std::span<const MetaballSphereOf> spheres);

    // An opaque/G2_EN item: a body, or with core set, a core in the lists from core_lists.
    void AddEnemy(VAddr item, bool core, VAddr view, VAddr frame_graph,
                  u32 core_lists = Scene::EnemyCoreLists);

    // A G_CH_Glass item, drawn in the game's order with its blend mode.
    void AddCharacterGlass(VAddr item);

    // A G2_EF_Main item of one of the game's lists, lit by point_lights of the view's lights.
    void AddEffect(VAddr item, u32 list, u32 point_lights);

    // A record of the view's decals: the matrices the game's Decal pass computes, then the record.
    void AddWorldDecal(VAddr record, const DecalView& view);

    // A Branch deformer record: a job that sways the renderer's copy of the instance.
    void AddBranchJob(VAddr record);

    // A branch ribbon item: a ribbon of the item's segments along each curve of three vertices.
    void AddBranch(VAddr item);

    // A Branch leaf item: its instance's vertices as patches of three, with the item's constants.
    void AddLeaf(VAddr item);

    // A leaf shadow item, drawn in each cascade its mask names as the casters are.
    void AddLeafShadow(VAddr item);

    // Remembers a Grass deformer record for the item that shares its indirect arguments.
    void AddGrassRecord(VAddr record);

    // A grass item and its deformer record: the kernel's constants, with those the game's grass
    // pass sets after the capture, then the draw's.
    void AddGrass(VAddr item, const GrassView& view);

    void AdvanceGrassPhase();

    // A shadow caster, for each cascade its mask names, with its category's index range if set.
    void AddCaster(VAddr item, const CasterCategory& category);

    // With simpler, the mesh's simpler copy draws them: first and count are multiples of 3.
    void AddCasterRange(u32 c, u32 list, const Meshes::Mesh& mesh, u32 first, u32 count, u32 caster,
                        bool simpler);

    void AddCasterCommand(u32 c, u32 list, u32 first_index, u32 count, u32 caster);

    // Writes a caster's commands for a cascade: the runs of its mesh's chunks that are not wholly
    // past one of the cascade's side planes, by CascadesHolding's margin. False, with nothing
    // written, when the world matrix is not affine.
    bool AddCasterChunks(u32 c, u32 list, u32 table, const float* world, const Meshes::Mesh& mesh,
                         u32 first, u32 count, u32 caster, bool simpler);

    // A Skin deformer record: a job that skins the renderer's copy of the instance.
    void AddSkin(VAddr record);

    // A SoftBody deformer record: the renderer simulates the instance's cloth with its own state
    // and writes it into the instance's copy, after any skin job of the instance.
    void AddSoftBody(VAddr record, const GridConstants& grid);

    // Keeps a world draw's unit for AddMovingDraws.
    void AddWorldUnit(const WorldUnit& unit);

    // Copies the world draws that moved on their own since the last frame into the Moving list,
    // with their last world-view-projection. One moved when its origin's move and its box's turn
    // add up to more than Moved of its box's distance: about a pixel of a 720-line picture.
    void AddMovingDraws(VAddr view);

private:
    // Puts the reversed depth, 1 near to 0 far, in the third column of a world-view-projection
    // matrix: from w alone where it can, as 0.5 (w - z) in float loses a centimetre at 400 m.
    void ReverseDepth(Matrix& m) const;

    struct Skin {
        u64 stream = 0;
        u64 palette = 0;
        u32 bones = 0;
        // The game's palette, which the packet's copies.
        VAddr source = 0;
    };

    // A mesh's stride, with its palette's bones in the high 16 bits to bound the bone reads.
    static u32 SkinnedStride(u32 stride, const Skin& skin) {
        return (stride & 0xffff) | std::min<u32>(skin.bones, 0xffff) << 16;
    }

    void DropSoftBody(Scene::SoftBodyDrop reason) {
        header.dropped_soft_bodies[static_cast<u32>(reason)]++;
    }

    // Writes a CH_Main item's decals to the packet and returns their index plus 1; 0 when the
    // material has none or its texture is not converted.
    u32 AddDecal(VAddr constants, VAddr pixel_constants, VAddr object);

    // Writes a G2_BG_Main item's material to the packet and returns its index plus 1; 0 when the
    // packet is full.
    u32 AddMainMaterial(VAddr item, u32 flags, VAddr vertex_constants, VAddr pixel_constants,
                        const Meshes::Mesh& mesh);

    // Writes a G2_BG_Layer item's layers to the packet, and a material that names them and holds
    // its gradation and hatching. Returns the material's index plus 1; 0 when the packet is full.
    u32 AddLayers(VAddr item, VAddr vertex_constants, VAddr pixel_constants);

    // Writes a G2_BG_Gem item's constants and maps to the packet and returns the index of its
    // Material plus 1.
    u32 AddGem(VAddr item, VAddr pixel_constants);

    // Writes a G2_BG_Interior item's constants, eye and maps to the packet and returns the index
    // of its Material plus 1. A room cube map not converted yet has handle 0.
    u32 AddRooms(VAddr item, VAddr vertex_constants, VAddr pixel_constants);

    // A Character or Interior draw's places in the clip history (ClipPlace). Its origin in the
    // world is its WorldView's under the view inverse that starts the pixel constants. An Interior
    // draw's vertex constants start with World instead: pixel_constants is 0 for it.
    std::pair<u32, u32> ClipHistory(VAddr mesh_key, u32 part, const Meshes::Mesh& mesh,
                                    const Skin& skin, VAddr vertex_constants,
                                    VAddr pixel_constants);

    // The draw's places in the frame's clip history and in the last frame's, which measure the
    // characters' own motion. An enemy's draw looks for itself in the last frame within
    // AlikeFarthest, or it would take another's place; a Character's does in MatchCharacterClips.
    std::pair<u32, u32> ClipPlace(ClipUnit unit, const Meshes::Mesh& mesh);

    // Writes a G2_CH_Main item's constants, and a glow item's blend constant, to a Character and
    // returns its index plus 1. clip is from ClipHistory.
    u32 AddCharacter(VAddr item, VAddr vertex_constants, VAddr pixel_constants, bool glow,
                     std::pair<u32, u32> clip);

    // Writes a G2_CH_Interior item's constants and cube maps to a Character and returns its index
    // plus 1. A cube map not converted yet has handle 0.
    u32 AddInterior(VAddr item, VAddr pixel_constants, std::pair<u32, u32> clip);

    // A Lambert item's Character: its pixel constants, then the three ShadowProj that follow
    // WorldViewProj in its vertex constants.
    u32 AddLambert(VAddr vertex_constants, VAddr pixel_constants);

    // The handle of a texture object's T#, when the game would bind it. With refresh, one the CPU
    // writes each frame, as a movie's surface, joins the frame's dynamic textures.
    u32 ScreenTexture(VAddr object, bool refresh);

    // The texture object a television's screen shows: the last frame of its movie when the movie
    // is ready, which the game's callback asks for at the draw, else the item's own.
    static VAddr VisionScreenObject(VAddr item);

    // A G2_BG_Vision item's Character: its pixel constants as the game's callback rewrites them
    // for screen, then its damage map and overlay, each replaced by the next one when the item
    // holds it.
    u32 AddVision(VAddr item, VAddr pixel_constants, VAddr screen, bool glow);

    // Copies a palette into the packet once for the users that share it. Returns its address there,
    // 0 when the packet has no room for it.
    u64 CopyPalette(VAddr palette, u32 bones);

    // The device address of a skinned instance's blended vertices, which its outlines share: the
    // first of them writes the job. 0 without bones or room: the outlines then blend themselves.
    u64 Blended(const Skin& skin, const Meshes::Mesh& mesh, u64 vertices);

    // The skin of an item whose shape is skinned, with the item's palette in the packet. False
    // when the item cannot be drawn.
    bool ReadSkin(VAddr item, VAddr shape, const Meshes::Mesh& mesh, Skin& skin);

    // A Branch shape's positions as the kernel and the ribbons read them.
    static bool IsBranchMesh(const Meshes::Mesh& mesh);

    // The renderer's copy of a Branch instance, with a timer, a phase and a word unused per curve.
    Deformers::Copy BranchCopy(VAddr vertex_buffer, VAddr shape, const Meshes::Mesh& mesh);

    // The mesh, vertices' address, whole patches of vertices and texture of a Branch item. False
    // when the item cannot be drawn: an untextured one would fill its quads with white.
    bool ReadBranchItem(VAddr item, u64 count_field, const Meshes::Mesh*& mesh, u64& address,
                        u32& vertices, u32& texture);

    CasterClips caster_clips{};
    // The commands each cascade's list holds beyond one per caster; the lists of a cascade share
    // one region and count in its first.
    std::array<std::array<u32, Scene::CasterLists>, Scene::Cascades> caster_runs{};
    // The packet's room, and in each count the items that found none.
    Scene::Room room;
    Scene::Room past_room{};
    Scene::Header header{};
    u64 frame;
    std::chrono::steady_clock::time_point part_start;
    u8* packet;
    Scene::Draw* draws;
    Scene::Caster* casters;
    u8* palettes;
    u64 palettes_address;
    Scene::SkinJob* skin_jobs;
    Scene::BlendJob* blend_jobs;
    u32* blend_groups;
    Scene::SoftBodyJob* soft_body_jobs;
    Scene::Decal* decals;
    Scene::Material* materials;
    Scene::Character* characters;
    Scene::Contour* contours;
    Scene::Leaf* leaves;
    Scene::LayerMaterial* layer_materials;
    Scene::Grass* grass;
    Scene::BranchJob* branch_jobs;
    Scene::Branch* branches;
    Scene::WorldDecal* world_decals;
    Scene::GlassMaterial* glass_materials;
    // The device address of the renderer's blended vertices, which holds room.blended_vertices.
    u64 blended;
    // The flags of the material that AddMainMaterial, AddLayers, AddGem or AddRooms added last: the
    // packet's memory is slow to read back.
    u32 material_flags{};
    float grass_advance = 0.0f;
    u32 hatching = 0;
    // The view's reversed depth, depth_scale w + depth_offset, where depth_from_w.
    double depth_scale = 0.0;
    double depth_offset = 0.0;
    bool depth_from_w = false;
};

} // namespace Gr2Port::Capture
