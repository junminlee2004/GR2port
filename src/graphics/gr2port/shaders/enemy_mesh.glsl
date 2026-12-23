// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Scene::EnemyMesh, and where Scene::EnemyDraw holds it.

#ifndef ENEMY_MESH_GLSL
#define ENEMY_MESH_GLSL

#extension GL_EXT_buffer_reference : require
#include "address.glsl"

layout(buffer_reference, std430, buffer_reference_align = 8) readonly buffer EnemyMesh {
    Address vertices;
    Address skin;
    Address palette;
    uint stride;
    uint displacement;
    uint elements[16];
    uint maps[8];
};
const uint EnemyDrawBytes = 904u;
const uint EnemyMeshOffset = 768u;

#endif
