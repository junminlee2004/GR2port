// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The records of the GPU particle tables, read as the game reads them. Include it after
// particle_pools.glsl and push constants with an effect_address and a description_address.

#extension GL_EXT_buffer_reference : require
#include "address.glsl"

// Tables the program only reads, so loads of values a wave shares can be scalar loads.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer RecordWords {
    uint words[];
};

// Four words of a record as one load.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer RecordRow {
    uvec4 row;
};

// Record sizes in bytes.
const uint ParticleBytes = 64u;
const uint EmitterBytes = 128u;
const uint DescriptionBytes = 256u;
const uint EffectBytes = 192u;

// Word `word` of record `index` of `size` bytes at `address`, as the game addresses it. The
// record's offset is 32 bits, so the base stays one value for every lane.
uint RecordWord(Address address, uint index, uint size, uint word) {
    return RecordWords(AddressAt(address, index * size)).words[word];
}

// Word `word` of record `index` of a table of `count`: 0 past the table, as the game's buffer
// loads past their records give.
uint TableWord(Address address, uint index, uint count, uint size, uint word) {
    const uint value = RecordWord(address, min(index, count - 1u), size, word);
    return index < count ? value : 0u;
}

// Four words of such a record, from word `word` on.
uvec4 TableRow(Address address, uint index, uint count, uint size, uint word) {
    const Address at = AddressAt(address, min(index, count - 1u) * size);
    const uvec4 value = RecordRow(AddressAt(at, 4u * word)).row;
    return index < count ? value : uvec4(0u);
}

vec4 TableVector(Address address, uint index, uint count, uint size, uint word) {
    return uintBitsToFloat(TableRow(address, index, count, size, word));
}

uint EffectWord(uint effect, uint word) {
    return TableWord(effect_address, effect, EffectCount, EffectBytes, word);
}

float EffectFloat(uint effect, uint word) {
    return uintBitsToFloat(EffectWord(effect, word));
}

vec4 EffectVector(uint effect, uint word) {
    return TableVector(effect_address, effect, EffectCount, EffectBytes, word);
}

uint DescriptionWord(uint description, uint word) {
    return TableWord(description_address, description, DescriptionCount, DescriptionBytes, word);
}

float DescriptionFloat(uint description, uint word) {
    return uintBitsToFloat(DescriptionWord(description, word));
}

vec4 DescriptionVector(uint description, uint word) {
    return TableVector(description_address, description, DescriptionCount, DescriptionBytes, word);
}
