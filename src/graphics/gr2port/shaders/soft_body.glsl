// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The SoftBody jobs of the scene packet, laid out as Scene::SoftBodyJob, and the state of an
// instance's particles.

#include "effectors.glsl"

layout(push_constant) uniform Push {
    Address jobs;
    Address effectors;
    Address grid;
    // The number of the frame.
    uint frame;
    // The time of the simulate pass's step, from the last frame drawn at 0 to this one at 1; below
    // 0 in a pass without a step.
    float step_at;
    // Whether the simulate pass is the frame's last.
    uint last_pass;
    // The time the write pass shows, from the step before the last at 0 to the last step at 1.
    float shown;
};

const uint JobBytes = 384u;

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer SoftBodyJob {
    Address skinned;
    Address particles;
    Address constraints;
    Address map;
    Address state;
    Address destination;
    uint reset;
    uint padding[3];
    uvec4 constants[15];
    uvec4 write[5];
};

// A particle's position after the last step and the one before it, in the world; its anchor in the
// last frame drawn, in the world; and its offset from the anchor after the step before the last and
// after the last, in the mesh's space.
struct Particle {
    vec4 position;
    vec4 previous;
    vec4 anchor;
    vec4 offset_before;
    vec4 offset;
};

// An instance's particles: a flag the write pass sets once they hold positions, and the last frame
// it drew them in. The simulate pass reads positions that other invocations store while it runs, as
// the game's program does.
layout(buffer_reference, std430, buffer_reference_align = 16) coherent buffer State {
    uint valid;
    uint frame_drawn;
    uint unused[6];
    Particle particles[];
};

// The workgroup's job.
SoftBodyJob Job() {
    return SoftBodyJob(AddressAt(jobs, gl_WorkGroupID.y, JobBytes));
}

uint Word(SoftBodyJob job, uint i) {
    return job.constants[i / 4u][i % 4u];
}

float Constant(SoftBodyJob job, uint i) {
    return uintBitsToFloat(Word(job, i));
}

// The three constants from i, a multiple of 4.
vec3 ConstantVector(SoftBodyJob job, uint i) {
    return uintBitsToFloat(job.constants[i / 4u].xyz);
}

// The matrix of the write constants, from the world into the mesh's space.
mat4 WriteMatrix(SoftBodyJob job) {
    return mat4(uintBitsToFloat(job.write[0]), uintBitsToFloat(job.write[1]),
                uintBitsToFloat(job.write[2]), uintBitsToFloat(job.write[3]));
}

// The matrix of the 16 constants from i, a multiple of 4: the game's matrices are column-major.
mat4 ConstantMatrix(SoftBodyJob job, uint i) {
    return mat4(uintBitsToFloat(job.constants[i / 4u]), uintBitsToFloat(job.constants[i / 4u + 1u]),
                uintBitsToFloat(job.constants[i / 4u + 2u]),
                uintBitsToFloat(job.constants[i / 4u + 3u]));
}
