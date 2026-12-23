// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"
#include "graphics/gr2port/scene.h"

// The constants and textures of the materials of kind 4's particles, which are meshes, as the game
// builds them for its programs.
namespace Gr2Port::ParticleMaterials {

/// A loaded texture's object, from the reference that holds it.
inline constexpr u64 ObjectOfReference = 8;
/// A particle system's attribute.
inline constexpr u64 SystemAttribute = 0x60;
/// The block of camera values, as FUN_014b4100 reads it.
inline constexpr u64 ContextClip = 0xd0;
inline constexpr u64 ContextLight = 0x2c0;
inline constexpr u64 ContextLightDirection = 0x2d0;
inline constexpr u64 ContextScreen = 0x2f0;

/// The game's constants of a mesh particle in the world's surfaces, as FUN_01401c50 builds them:
/// three identity matrices, since the particle's own come from the simulation, and the gradation.
void WriteSurfaceMaterial(Scene::ParticleDraw& record, VAddr material, VAddr object, VAddr shape,
                          VAddr system);

/// The constants of kind 4's gem meshes, as FUN_013fc280 builds them for FUN_014bdc00, which hands
/// it identity matrices: the refraction maps the view's directions by the material's radius.
void WriteGemMaterial(Scene::ParticleDraw& record, VAddr material);

/// The constants of kind 4's effect meshes, as FUN_014147a0 builds them for FUN_014bf7e0. The
/// vertex program reads only the displacement's words.
void WriteEffectMaterial(Scene::ParticleDraw& record, VAddr material, VAddr object, VAddr context,
                         u32 point_lights);

} // namespace Gr2Port::ParticleMaterials
