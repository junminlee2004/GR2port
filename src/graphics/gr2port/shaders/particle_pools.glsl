// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The records of the GPU particle tables the game makes, and the largest particle and emitter
// pools it makes. The programs read a record past a table or pool as 0, as the game's buffer loads
// past their records give, and drop a write to one.
const uint ParticleCount = 163840u;
const uint EmitterCount = 98304u;
const uint DescriptionCount = 0x8000u;
const uint EffectCount = 0x600u;
const uint MaterialCount = 0x10000u;

// Marks in an emitter's record: in word 10, that it has no owner; in word 14, that an owner has
// just taken it, so its ring is to be cleared.
const uint DeadMark = 0x27bc86aau;
const uint FreshMark = 0x27bc86abu;

// A program that defines POOL_DESCRIPTIONS as the description table's address reads the records of
// the pools particles.cpp made, at the game's sizes, from past the table.
#ifdef POOL_DESCRIPTIONS
#include "address.glsl"

layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer PoolRecords {
    uint particles;
    uint emitters;
};

PoolRecords Pools() {
    return PoolRecords(AddressAt(POOL_DESCRIPTIONS, DescriptionCount * 256u));
}

// The particle pool's records, from 1 to ParticleCount.
uint PoolParticles() {
    return clamp(Pools().particles, 1u, ParticleCount);
}

// The emitter pool's records, from 1 to EmitterCount.
uint PoolEmitters() {
    return clamp(Pools().emitters, 1u, EmitterCount);
}

// The records of the pool or table whose records take `size` bytes: particles, emitters,
// effects, descriptions or materials.
uint RecordsOfSize(uint size) {
    return size == 64u    ? PoolParticles()
           : size == 128u ? PoolEmitters()
           : size == 192u ? EffectCount
           : size == 256u ? DescriptionCount
                          : MaterialCount;
}
#endif
