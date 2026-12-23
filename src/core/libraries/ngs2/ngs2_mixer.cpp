// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>
#include "core/libraries/ngs2/ngs2.h"
#include "core/libraries/ngs2/ngs2_error.h"
#include "core/libraries/ngs2/ngs2_mixer_state.h"
#include "core/recompiled/recompiled.h"

namespace Libraries::Ngs2::Mixer {

namespace {

// Samples of the fades that start, pause and end a voice.
constexpr u32 FadeSamples = 64;

enum RackId : u32 {
    RackSampler = 0x1000,
    RackSubmixer = 0x2000,
    RackReverb = 0x2001,
    RackMastering = 0x3000,
    RackCustomSubmixer = 0x4002,
};

// Events kicked by the game, applied by the next render.
enum Request : u32 {
    RequestPlay = 1u << 0,
    RequestStop = 1u << 1,
    RequestStopImmediate = 1u << 2,
    RequestKill = 1u << 3,
    RequestPause = 1u << 4,
    RequestResume = 1u << 5,
};

enum ParamId : u32 {
    ParamMatrixLevels = 0x1,
    ParamPortVolume = 0x2,
    ParamPortMatrix = 0x3,
    ParamPatch = 0x5,
    ParamEvent = 0x6,
    ParamSamplerSetup = 0x10000000,
    ParamSamplerBlocks = 0x10000001,
    ParamSamplerPitch = 0x10000005,
    ParamSamplerEnvelope = 0x10000006,
    ParamSamplerFilter = 0x1000000a,
    ParamSubmixerSetup = 0x20000000,
    ParamSubmixerEnvelope = 0x20000001,
    ParamSubmixerCompressor = 0x20000002,
    ParamSubmixerUserFx = 0x20000004,
    ParamSubmixerFilter = 0x20000006,
    ParamReverbSetup = 0x20010000,
    ParamReverbI3dl2 = 0x20010001,
    ParamMasteringSetup = 0x30000000,
    ParamMasteringLfe = 0x30000002,
    ParamMasteringLimiter = 0x30000003,
    ParamMasteringGain = 0x30000004,
    ParamMasteringOutput = 0x30000005,
    ParamDelay = 0x40001d00,
};

// What the effect handler of the game is told about the voice. The paused and stopped bits are
// those of the voice state.
enum FxFlag : u32 {
    FxFirst = 0x3,
    FxStoppedNow = 0x8,
    FxKilled = 0x20,
};

bool IsSampler(const Rack* rack) {
    return rack->id == RackSampler;
}

bool IsMastering(const Rack* rack) {
    return rack->id == RackMastering;
}

// The voice is free again: nothing of its last use is left but its routing.
void EndVoice(Voice& voice) {
    voice.flags = 0;
    voice.requests = 0;
    if (voice.sampler) {
        ResetDecode(*voice.sampler);
    }
}

void KickEvent(Voice& voice, u32 event) {
    if (event == 0) {
        voice.flags = StateInUse;
        voice.requests = RequestPlay;
        ResetEnvelope(voice.envelope);
        for (Filter& filter : voice.filters) {
            filter.changed = true;
            filter.restart = true;
        }
        voice.compressor.changed = true;
        voice.compressor.restart = true;
        voice.mastering.lfe_changed = true;
        voice.mastering.restart = true;
        if (voice.reverb) {
            voice.reverb->changed = true;
            voice.reverb->restart = true;
        }
        if (voice.delay) {
            voice.delay->changed = true;
            voice.delay->restart = true;
        }
        return;
    }
    if ((voice.flags & StateInUse) == 0) {
        return;
    }
    switch (event) {
    case 1:
        voice.requests |= RequestStop;
        break;
    case 2:
        voice.requests |= RequestStopImmediate;
        break;
    case 3:
        voice.requests |= RequestKill;
        break;
    case 4:
        voice.requests = (voice.requests & ~RequestResume) | RequestPause;
        break;
    case 5:
        voice.requests = (voice.requests & ~RequestPause) | RequestResume;
        break;
    default:
        break;
    }
}

// Holds a value of the game between 0 and most. A value that is not a number counts as zero.
float Limit(float value, float most) {
    return value >= 0.0f ? std::min(value, most) : 0.0f;
}

void ControlOne(Voice& voice, const void* param, Resolver resolve) {
    const u32 id = Read<OrbisNgs2VoiceParamHeader>(param, 0).id;
    switch (id) {
    case ParamMatrixLevels: {
        const u32 matrix = Read<u32>(param, 8);
        const u32 count = std::min(Read<u32>(param, 0xc), MaxMatrixLevels);
        const float* levels = Read<const float*>(param, 0x10);
        if (matrix < voice.matrices.size() && levels) {
            voice.matrices[matrix].count = count;
            std::copy_n(levels, count, voice.matrices[matrix].levels.begin());
        }
        break;
    }
    case ParamPortVolume:
        if (const u32 port = Read<u32>(param, 8); port < voice.rack->max_ports) {
            voice.ports[port].volume = Read<float>(param, 0xc);
        }
        break;
    case ParamPortMatrix:
        if (const u32 port = Read<u32>(param, 8); port < voice.rack->max_ports) {
            voice.ports[port].matrix = Read<s32>(param, 0xc);
        }
        break;
    case ParamPatch:
        if (const u32 port = Read<u32>(param, 8); port < voice.rack->max_ports) {
            voice.ports[port].input = Read<u32>(param, 0xc);
            voice.ports[port].dest = resolve(Read<u64>(param, 0x10));
            voice.ports[port].fresh = true;
        }
        break;
    case ParamEvent:
        KickEvent(voice, Read<u32>(param, 8));
        break;
    case ParamSamplerSetup:
        if (IsSampler(voice.rack)) {
            SetupSampler(voice, param);
        }
        break;
    case ParamSamplerBlocks:
        AddBlocks(voice, param);
        break;
    case ParamSamplerPitch:
        if (voice.sampler) {
            voice.sampler->pitch = Read<float>(param, 8);
        }
        break;
    case ParamSamplerEnvelope:
    case ParamSubmixerEnvelope:
        SetEnvelope(voice.envelope, param);
        break;
    case ParamSamplerFilter:
    case ParamSubmixerFilter:
        SetFilter(voice, param);
        break;
    case ParamSubmixerCompressor: {
        Compressor& compressor = voice.compressor;
        compressor.flags = Read<u32>(param, 8);
        compressor.threshold = Limit(Read<float>(param, 0xc), 1.0f);
        compressor.ratio = Limit(Read<float>(param, 0x10), 1.0f);
        compressor.knee = Limit(Read<float>(param, 0x14), 1.0f);
        compressor.attack_time = Limit(Read<float>(param, 0x18), 1.0f);
        compressor.release_time = Limit(Read<float>(param, 0x1c), 10.0f);
        compressor.level = Limit(Read<float>(param, 0x20), 32.0f);
        compressor.set = true;
        compressor.changed = true;
        break;
    }
    case ParamSubmixerSetup:
    case ParamReverbSetup:
        voice.channels = std::clamp<u32>(Read<u32>(param, 8), 1, MaxChannels);
        voice.ports = {};
        break;
    case ParamReverbI3dl2:
        if (voice.reverb) {
            SetReverb(*voice.reverb, param);
        }
        break;
    case ParamMasteringSetup: {
        voice.channels = std::clamp<u32>(Read<u32>(param, 8), 1, MaxChannels);
        // The start values: a low pass at 120 Hz, a limiter at full scale and gains of one.
        Mastering& mastering = voice.mastering;
        mastering.lfe_filter = true;
        mastering.lfe_frequency = 120;
        mastering.lfe_changed = true;
        mastering.gain.fill(1.0f);
        Compressor& limiter = voice.compressor;
        limiter = {};
        limiter.threshold = 1.0f;
        limiter.attack_time = 0.001f;
        limiter.release_time = 0.01f;
        limiter.level = 1.0f;
        limiter.set = true;
        limiter.changed = true;
        limiter.restart = true;
        break;
    }
    case ParamMasteringLfe:
        voice.mastering.lfe_filter = Read<u32>(param, 8) != 0;
        voice.mastering.lfe_frequency = Read<u32>(param, 0xc);
        voice.mastering.lfe_changed = true;
        break;
    case ParamMasteringLimiter: {
        const float threshold = Read<float>(param, 0xc);
        voice.compressor.flags = Read<u32>(param, 8) != 0 ? 0 : 1;
        voice.compressor.threshold = Limit(threshold, 4.0f);
        voice.compressor.set = true;
        voice.compressor.changed = true;
        break;
    }
    case ParamMasteringGain: {
        // One level for the low frequency effects channel, one for the others.
        voice.mastering.gain.fill(Limit(Read<float>(param, 8), 4.0f));
        voice.mastering.gain[LfeChannel] = Limit(Read<float>(param, 0xc), 4.0f);
        break;
    }
    case ParamSubmixerUserFx:
        voice.fx = Read<OrbisNgs2UserFxProcessHandler>(param, 8);
        voice.fx_data = {Read<u64>(param, 0x10), Read<u64>(param, 0x18), Read<u64>(param, 0x20)};
        break;
    case ParamMasteringOutput:
        voice.mastering.output = Read<u32>(param, 8);
        break;
    case ParamDelay:
        if (voice.delay) {
            SetDelay(*voice.delay, param);
        }
        break;
    default:
        // A custom rack names its setup by its own id; like the others it starts with the channels.
        if ((id & 0xffff) == 0 && id >= 0x40000000) {
            voice.channels = std::clamp<u32>(Read<u32>(param, 8), 1, MaxChannels);
            voice.ports = {};
        }
        break;
    }
}

// The level a channel has in a channel of another layout when the game gives no matrix. The
// layouts are mono, stereo, 5.1 and 7.1, in the order left, right, centre, low frequency
// effects, the two at the sides, the two at the back; a mono channel is a centre.
float DefaultLevel(u32 in_channels, u32 out_channels, u32 in, u32 out) {
    const auto known = [](u32 channels) {
        return channels == 1 || channels == 2 || channels == 6 || channels == 8;
    };
    if (in_channels == out_channels || !known(in_channels) || !known(out_channels)) {
        return in == out ? 1.0f : 0.0f;
    }
    enum : u32 { Left, Right, Centre, Lfe, SideLeft, SideRight, BackLeft, BackRight };
    const u32 from = in_channels == 1 ? Centre : in;
    const u32 to = out_channels == 1 ? Centre : out;
    const bool kept = out_channels == 1 ? from == Centre : from < out_channels;
    if (kept) {
        return from == to ? 1.0f : 0.0f;
    }
    const bool left_side = from == Left || from == SideLeft || from == BackLeft;
    switch (from) {
    case Left:
    case Right:
        // Only mono lacks them.
        return 0.70710677f;
    case Centre:
        // Only stereo lacks it.
        return 0.70710677f;
    case Lfe:
        return 0.0f;
    case SideLeft:
    case SideRight:
        return out_channels == 1 || (to == Left) == left_side ? 0.5f : 0.0f;
    default:
        if (out_channels == 6) {
            return to == (left_side ? SideLeft : SideRight) ? 1.0f : 0.0f;
        }
        return out_channels == 1 || (to == Left) == left_side ? 0.5f : 0.0f;
    }
}

// Adds system.out through each patched port of the voice into the input of its destination.
void Send(System& system, Voice& voice) {
    const u32 grain = system.grain;
    const float per_sample = 1.0f / static_cast<float>(grain);
    // A voice that starts in this render has no last render to run from.
    const bool starts = (voice.events & RequestPlay) != 0;
    for (u32 p = 0; p < voice.rack->max_ports; ++p) {
        Port& port = voice.ports[p];
        Voice* dest = port.dest;
        if (!dest) {
            continue;
        }
        const bool jump = starts || port.fresh;
        const float volume_from = jump ? port.volume : port.last_volume;
        const u32 in_channels = voice.channels;
        const u32 out_channels = dest->channels;
        Matrix* matrix = port.matrix >= 0 && static_cast<u32>(port.matrix) < voice.matrices.size()
                             ? &voice.matrices[port.matrix]
                             : nullptr;
        if (matrix && matrix->count < in_channels * out_channels) {
            matrix = nullptr;
        }
        const bool heard = dest->active && !dest->input.empty();
        for (u32 o = 0; heard && o < out_channels; ++o) {
            float* to = &dest->input[static_cast<size_t>(o) * grain];
            for (u32 i = 0; i < in_channels; ++i) {
                // A level per destination channel and source channel, destination first.
                const u32 index = o * in_channels + i;
                const float level =
                    matrix ? matrix->levels[index] : DefaultLevel(in_channels, out_channels, i, o);
                const float level_from = matrix && !jump ? matrix->last_levels[index] : level;
                const float from_gain = volume_from * level_from;
                const float to_gain = port.volume * level;
                if (from_gain == 0.0f && to_gain == 0.0f) {
                    continue;
                }
                const float* from = &system.out[static_cast<size_t>(i) * grain];
                if (from_gain == to_gain) {
                    for (u32 s = 0; s < grain; ++s) {
                        to[s] += from[s] * to_gain;
                    }
                } else {
                    const float slope = (to_gain - from_gain) * per_sample;
                    for (u32 s = 0; s < grain; ++s) {
                        to[s] += from[s] * (from_gain + slope * static_cast<float>(s));
                    }
                }
            }
        }
        // The ports of a voice that share a matrix: only the first runs from its last levels.
        if (matrix) {
            matrix->last_levels = matrix->levels;
        }
        port.last_volume = port.volume;
        port.fresh = false;
    }
}

// The events kicked since the last render, before the voice renders: the state they lead to
// and the shape they give the grain.
void BeginEvents(Voice& voice) {
    voice.events = voice.requests;
    voice.requests = 0;
    voice.transition = Transition::None;
    voice.active = false;
    if ((voice.flags & StateInUse) == 0) {
        voice.events = 0;
        voice.active = voice.linked;
        return;
    }
    u32& events = voice.events;
    if (events & RequestPlay) {
        voice.fx_first = true;
    }
    if (events & RequestPause) {
        if (voice.flags & StatePaused) {
            events &= ~RequestPause;
        } else if (events & RequestPlay) {
            // Paused before it ever played: nothing to fade.
            events &= ~RequestPause;
            voice.flags |= StatePaused;
        } else {
            voice.transition = Transition::FadeOutTail;
        }
    }
    if (events & RequestResume) {
        if (voice.flags & StatePaused) {
            voice.flags &= ~StatePaused;
            voice.transition = Transition::FadeIn;
        } else {
            events &= ~RequestResume;
        }
    }
    if (events & RequestStop) {
        if (voice.envelope.set && (voice.flags & StatePaused) == 0) {
            // The envelope ends the voice: by its release points, or at once without any.
            events &= ~RequestStop;
        } else {
            voice.transition = Transition::FadeOutHead;
        }
        voice.flags |= StateStopped;
    }
    if (events & (RequestStopImmediate | RequestKill)) {
        voice.transition = Transition::FadeOutHead;
    }
    if (voice.flags & StatePaused) {
        return;
    }
    voice.flags |= StatePlaying;
    voice.active = true;
}

// After the voice rendered: a pause takes hold, a stop frees the voice.
void EndEvents(Voice& voice) {
    const u32 events = voice.events;
    voice.events = 0;
    if (events & RequestPause) {
        voice.flags = (voice.flags & ~StatePlaying) | StatePaused;
    }
    if (events & (RequestStop | RequestStopImmediate | RequestKill)) {
        EndVoice(voice);
        voice.linked = false;
    }
}

// Shapes the first channels planes of the grain in system.out by transition.
void ApplyTransition(System& system, Transition transition, u32 channels) {
    const u32 grain = system.grain;
    const u32 fade = std::min(FadeSamples, grain);
    for (u32 ch = 0; ch < channels; ++ch) {
        float* out = &system.out[static_cast<size_t>(ch) * grain];
        switch (transition) {
        case Transition::FadeOutTail:
            for (u32 i = 0; i < fade; ++i) {
                out[grain - fade + i] *= 1.0f - static_cast<float>(i) / fade;
            }
            break;
        case Transition::FadeIn:
            for (u32 i = 0; i < fade; ++i) {
                out[i] *= static_cast<float>(i) / fade;
            }
            break;
        case Transition::FadeOutHead:
            for (u32 i = 0; i < fade; ++i) {
                out[i] *= 1.0f - static_cast<float>(i) / fade;
            }
            std::fill(out + fade, out + grain, 0.0f);
            break;
        default:
            break;
        }
    }
}

void ApplyGain(System& system, const Voice& voice) {
    for (u32 ch = 0; ch < voice.channels; ++ch) {
        float* out = &system.out[static_cast<size_t>(ch) * system.grain];
        for (u32 i = 0; i < system.grain; ++i) {
            out[i] *= system.gain[i];
        }
    }
}

// Calls the effect handler of the game on the grain in system.out.
void RunUserFx(System& system, Voice& voice) {
    if (!voice.fx) {
        return;
    }
    std::array<float*, MaxChannels> planes;
    for (u32 ch = 0; ch < MaxChannels; ++ch) {
        planes[ch] = &system.out[static_cast<size_t>(ch) * system.grain];
    }
    OrbisNgs2UserFxProcessContext context{};
    context.aChannelData = planes.data();
    context.userData0 = voice.fx_data[0];
    context.userData1 = voice.fx_data[1];
    context.userData2 = voice.fx_data[2];
    context.flags = (voice.fx_first ? FxFirst : 0) | (voice.flags & (StatePaused | StateStopped)) |
                    ((voice.events & RequestStopImmediate) ? FxStoppedNow : 0) |
                    ((voice.events & RequestKill) ? FxKilled : 0);
    context.numChannels = voice.channels;
    context.numGrainSamples = system.grain;
    context.sampleRate = system.sample_rate;
    Core::Recompiled::Call(voice.fx, &context);
    voice.fx_first = false;
}

void RenderSamplerVoice(System& system, Voice& voice) {
    if (!voice.sampler) {
        return;
    }
    if (!voice.active) {
        if (voice.flags & StatePaused) {
            voice.sampler->state.envelope_height = 1.0f;
        }
        return;
    }
    const bool data_left = RenderSampler(system, voice);
    RunFilters(system, voice, 0, system.out.data());
    bool envelope_left = true;
    if (voice.envelope.set) {
        envelope_left = RunEnvelope(system, voice);
        ApplyGain(system, voice);
    }
    RunFilters(system, voice, 1, system.out.data());
    ApplyTransition(system, voice.transition, voice.channels);
    Send(system, voice);
    voice.sampler->state.envelope_height = voice.envelope.set ? voice.envelope.height : 1.0f;
    if (!data_left || !envelope_left) {
        voice.events |= RequestKill;
    }
}

// A mixing voice: its input through its effects into system.out, then on through its ports.
void RenderMixVoice(System& system, Voice& voice) {
    if (!voice.active) {
        return;
    }
    if (voice.reverb) {
        RunReverb(system, voice);
        ApplyTransition(system, voice.transition, voice.channels);
        Send(system, voice);
        return;
    }
    if (voice.delay) {
        RunDelay(system, voice);
        ApplyTransition(system, voice.transition, voice.channels);
        Send(system, voice);
        return;
    }
    if (voice.rack->id != RackSubmixer) {
        // A custom rack of modules the mixer does not make: nothing of it goes on.
        std::fill(system.out.begin(), system.out.end(), 0.0f);
        Send(system, voice);
        return;
    }
    std::memcpy(system.out.data(), voice.input.data(),
                static_cast<size_t>(voice.channels) * system.grain * sizeof(float));
    RunFilters(system, voice, 0, system.out.data());
    bool envelope_left = true;
    if (voice.envelope.set) {
        envelope_left = RunEnvelope(system, voice);
        ApplyGain(system, voice);
    }
    RunCompressor(system, voice, voice.channels);
    RunUserFx(system, voice);
    RunFilters(system, voice, 1, system.out.data());
    ApplyTransition(system, voice.transition, voice.channels);
    Send(system, voice);
    if (!envelope_left) {
        voice.events |= RequestKill;
    }
}

float Clamp1(float value) {
    return std::clamp(value, -1.0f, 1.0f);
}

// The low pass of the low frequency effects channel: a fourth-order Chebyshev filter with 0.1 dB
// of ripple.
void ShapeLfeFilter(Mastering& mastering, u32 sample_rate) {
    const double ripple = std::sqrt(std::pow(10.0, 0.01) - 1.0);
    const double spread = std::asinh(1.0 / ripple) / 4.0;
    const double pi = 3.14159265358979323846;
    const double warp = std::tan(pi * mastering.lfe_frequency / sample_rate);
    for (u32 step = 0; step < 2; ++step) {
        const double angle = pi * (2.0 * step + 1.0) / 8.0;
        const double real = std::sinh(spread) * std::sin(angle);
        const double size = std::hypot(real, std::cosh(spread) * std::cos(angle));
        const double w = size * warp;
        const double damp = w * 2.0 * real / size;
        const double scale = 1.0 / (1.0 + damp + w * w);
        // The gain of the whole filter sits in its first step.
        const double gain = step == 0 ? 1.0 / std::sqrt(1.0 + ripple * ripple) : 1.0;
        const double b = w * w * scale;
        mastering.lfe_coefs[step] = {
            static_cast<float>(b * gain), static_cast<float>(2.0 * b * gain),
            static_cast<float>(b * gain), static_cast<float>(2.0 * (1.0 - w * w) * scale),
            static_cast<float>(-(1.0 - damp + w * w) * scale)};
    }
    // The gain of the second step moves to the first, which keeps the second at 1, 2, 1.
    const float second = mastering.lfe_coefs[1][0];
    for (u32 i = 0; i < 3; ++i) {
        mastering.lfe_coefs[0][i] *= second;
        mastering.lfe_coefs[1][i] /= second;
    }
}

// A mastering voice: its mix through its low pass, limiter and gain into the buffer of the game.
void WriteOutput(System& system, Voice& voice, const OrbisNgs2RenderBufferInfo* buffers,
                 u32 count) {
    Mastering& mastering = voice.mastering;
    if (!voice.active || mastering.output >= count || !buffers[mastering.output].buffer) {
        return;
    }
    const OrbisNgs2RenderBufferInfo& buffer = buffers[mastering.output];
    const u32 grain = system.grain;
    const u32 channels = std::min(buffer.numChannels, MaxChannels);
    if (channels == voice.channels) {
        std::memcpy(system.out.data(), voice.input.data(),
                    static_cast<size_t>(channels) * grain * sizeof(float));
    } else {
        // The buffer has another layout than the voice.
        std::fill(system.out.begin(), system.out.end(), 0.0f);
        for (u32 o = 0; o < channels; ++o) {
            float* to = &system.out[static_cast<size_t>(o) * grain];
            for (u32 i = 0; i < voice.channels; ++i) {
                const float level = DefaultLevel(voice.channels, channels, i, o);
                if (level == 0.0f) {
                    continue;
                }
                const float* from = &voice.input[static_cast<size_t>(i) * grain];
                for (u32 s = 0; s < grain; ++s) {
                    to[s] += from[s] * level;
                }
            }
        }
    }
    if (mastering.lfe_changed) {
        ShapeLfeFilter(mastering, system.sample_rate);
        mastering.lfe_changed = false;
    }
    if (mastering.restart || !mastering.lfe_filter) {
        mastering.lfe_history = {};
    }
    if (mastering.lfe_filter && voice.channels > 4 && channels > LfeChannel) {
        float* samples = &system.out[static_cast<size_t>(LfeChannel) * grain];
        for (u32 step = 0; step < 2; ++step) {
            const auto& c = mastering.lfe_coefs[step];
            auto& history = mastering.lfe_history[step];
            float x1 = history[0];
            float x2 = history[1];
            float y1 = history[2];
            float y2 = history[3];
            for (u32 i = 0; i < grain; ++i) {
                const float x = samples[i];
                const float y = c[0] * x + c[1] * x1 + c[2] * x2 + c[3] * y1 + c[4] * y2;
                x2 = x1;
                x1 = x;
                y2 = y1;
                y1 = y;
                samples[i] = y;
            }
            history = {x1, x2, y1, y2};
        }
    }
    RunCompressor(system, voice, channels);
    if (mastering.restart) {
        mastering.last_gain = mastering.gain;
        mastering.restart = false;
    }
    for (u32 ch = 0; ch < channels; ++ch) {
        const float from_gain = mastering.last_gain[ch];
        const float to_gain = mastering.gain[ch];
        if (from_gain == 1.0f && to_gain == 1.0f) {
            continue;
        }
        const float slope = (to_gain - from_gain) / static_cast<float>(grain);
        float* samples = &system.out[static_cast<size_t>(ch) * grain];
        for (u32 s = 0; s < grain; ++s) {
            samples[s] *= from_gain + slope * static_cast<float>(s);
        }
    }
    mastering.last_gain = mastering.gain;
    ApplyTransition(system, voice.transition, channels);
    const u32 type = buffer.waveformType;
    for (u32 ch = 0; ch < channels; ++ch) {
        const float* from = &system.out[static_cast<size_t>(ch) * grain];
        for (u32 s = 0; s < grain; ++s) {
            const size_t at = static_cast<size_t>(s) * buffer.numChannels + ch;
            if (type == 0x18) {
                static_cast<float*>(buffer.buffer)[at] = from[s];
            } else if (type == 0x12) {
                static_cast<s16*>(buffer.buffer)[at] = static_cast<s16>(Clamp1(from[s]) * 32767.0f);
            }
        }
    }
}

} // namespace

System* CreateSystem(u32 sample_rate, u32 grain_samples) {
    auto* system = new System;
    system->sample_rate = sample_rate;
    system->grain = grain_samples;
    system->out.assign(static_cast<size_t>(MaxChannels) * grain_samples, 0.0f);
    system->gain.assign(grain_samples, 1.0f);
    system->decode.assign(MaxChannels * DecodeFrames, 0.0f);
    return system;
}

void DestroySystem(System* system) {
    for (Rack* rack : std::vector<Rack*>(system->racks)) {
        DestroyRack(rack);
    }
    delete system;
}

Rack* CreateRack(System* system, u32 rack_id, const void* option) {
    std::scoped_lock lock{system->mutex};
    auto* rack = new Rack;
    rack->system = system;
    rack->id = rack_id;
    // Without an option a rack has one voice, one matrix and one port.
    const u32 max_voices = option ? Read<u32>(option, 0x20) : 1;
    const u32 max_matrices = option ? Read<u32>(option, 0x28) : 1;
    rack->max_ports = std::min(option ? Read<u32>(option, 0x2c) : 1, MaxPorts);
    rack->voices.resize(max_voices);
    for (u32 i = 0; i < max_voices; ++i) {
        Voice& voice = rack->voices[i];
        voice.rack = rack;
        voice.index = i;
        voice.matrices.resize(max_matrices);
        if (!IsSampler(rack)) {
            voice.channels = MaxChannels;
            voice.input.assign(static_cast<size_t>(MaxChannels) * system->grain, 0.0f);
        }
        if (rack_id == RackReverb) {
            // The reverb option follows the rack option: channels, then the size.
            voice.reverb = MakeReverb(system->sample_rate, option ? Read<u32>(option, 0x84) : 1);
        }
        if (rack_id == RackCustomSubmixer && option) {
            voice.delay = MakeDelay(option);
        }
    }
    system->racks.push_back(rack);
    return rack;
}

void DestroyRack(Rack* rack) {
    System* system = rack->system;
    std::scoped_lock lock{system->mutex};
    std::erase(system->racks, rack);
    // Ports elsewhere that lead into the rack lead nowhere now.
    for (Rack* other : system->racks) {
        for (Voice& voice : other->voices) {
            for (Port& port : voice.ports) {
                if (port.dest && port.dest->rack == rack) {
                    port.dest = nullptr;
                }
            }
        }
    }
    for (Voice& voice : rack->voices) {
        if (voice.sampler && voice.sampler->at9) {
            Atrac9ReleaseHandle(voice.sampler->at9);
        }
    }
    delete rack;
}

u32 NumVoices(const Rack* rack) {
    return static_cast<u32>(rack->voices.size());
}

Voice* GetVoice(Rack* rack, u32 index) {
    return index < rack->voices.size() ? &rack->voices[index] : nullptr;
}

s32 Control(Voice* voice, const void* params, Resolver resolve) {
    if (!voice) {
        return ORBIS_NGS2_ERROR_INVALID_VOICE_HANDLE;
    }
    std::scoped_lock lock{voice->rack->system->mutex};
    voice->linked = !IsSampler(voice->rack);
    const u8* param = static_cast<const u8*>(params);
    while (param) {
        ControlOne(*voice, param, resolve);
        const s16 next = Read<OrbisNgs2VoiceParamHeader>(param, 0).next;
        if (next == 0) {
            break;
        }
        param += next;
    }
    return 0;
}

s32 GetState(Voice* voice, void* out, size_t size) {
    if (!voice) {
        return ORBIS_NGS2_ERROR_INVALID_VOICE_HANDLE;
    }
    if (!out) {
        return ORBIS_NGS2_ERROR_INVALID_OUT_ADDRESS;
    }
    if (size < sizeof(u32)) {
        return ORBIS_NGS2_ERROR_INVALID_OUT_SIZE;
    }
    std::scoped_lock lock{voice->rack->system->mutex};
    SamplerState state{};
    if (voice->sampler && voice->flags != 0) {
        state = voice->sampler->state;
    }
    state.flags = voice->flags;
    std::memset(out, 0, size);
    std::memcpy(out, &state, std::min(size, sizeof(state)));
    return 0;
}

s32 Render(System* system, const OrbisNgs2RenderBufferInfo* buffers, u32 count) {
    std::scoped_lock lock{system->mutex};
    for (u32 i = 0; i < count; ++i) {
        if (buffers[i].buffer) {
            std::memset(buffers[i].buffer, 0, buffers[i].bufferSize);
        }
    }
    // The inputs start empty; each mixing voice counts the mixing voices that feed it.
    for (Rack* rack : system->racks) {
        for (Voice& voice : rack->voices) {
            if (!voice.input.empty()) {
                std::fill(voice.input.begin(), voice.input.end(), 0.0f);
            }
            voice.pending = 0;
            voice.processed = false;
            BeginEvents(voice);
        }
    }
    for (Rack* rack : system->racks) {
        if (IsSampler(rack) || IsMastering(rack)) {
            continue;
        }
        for (Voice& voice : rack->voices) {
            for (u32 p = 0; p < rack->max_ports; ++p) {
                if (voice.ports[p].dest) {
                    ++voice.ports[p].dest->pending;
                }
            }
        }
    }
    for (Rack* rack : system->racks) {
        if (IsSampler(rack)) {
            for (Voice& voice : rack->voices) {
                if (voice.flags != 0) {
                    RenderSamplerVoice(*system, voice);
                }
            }
        }
    }
    // A mixing voice renders once every voice that feeds it has.
    bool progress = true;
    while (progress) {
        progress = false;
        for (Rack* rack : system->racks) {
            if (IsSampler(rack) || IsMastering(rack)) {
                continue;
            }
            for (Voice& voice : rack->voices) {
                if (voice.processed || voice.pending != 0) {
                    continue;
                }
                voice.processed = true;
                progress = true;
                RenderMixVoice(*system, voice);
                for (u32 p = 0; p < rack->max_ports; ++p) {
                    if (voice.ports[p].dest) {
                        --voice.ports[p].dest->pending;
                    }
                }
            }
        }
    }
    for (Rack* rack : system->racks) {
        if (IsMastering(rack)) {
            for (Voice& voice : rack->voices) {
                WriteOutput(*system, voice, buffers, count);
            }
        }
    }
    for (Rack* rack : system->racks) {
        for (Voice& voice : rack->voices) {
            if (voice.events != 0) {
                EndEvents(voice);
            }
        }
    }
    return 0;
}

} // namespace Libraries::Ngs2::Mixer
