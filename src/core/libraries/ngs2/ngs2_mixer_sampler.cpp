// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include "core/libraries/ngs2/ngs2_mixer_state.h"
#include "core/libraries/ngs2/ngs2_vag_coefs.h"

extern "C" {
#include <decoder.h>
}

namespace Libraries::Ngs2::Mixer {

namespace {

// Decoded frames a sampler voice holds: more than one grain at the highest pitch plus one codec
// frame.
constexpr u32 FifoFrames = 8192;
// The pitch converter steps in 2.14 fixed point and weighs four frames for each sample, with one
// of 512 sets of weights by the fraction of its position.
constexpr u32 PitchOne = 1u << 14;
constexpr u32 PitchTaps = 4;
constexpr u32 PitchPhases = 512;

enum WaveformType : u32 {
    WaveformPcmI8 = 0x10,
    WaveformPcmU8 = 0x11,
    WaveformPcmI16L = 0x12,
    WaveformPcmF64B = 0x1b,
    WaveformVag = 0x1c,
    WaveformAtrac9 = 0x40,
};

bool IsPcm(u32 type) {
    return type >= WaveformPcmI8 && type <= WaveformPcmF64B;
}

u32 PcmBytes(u32 type) {
    static constexpr std::array<u32, 12> bytes = {1, 1, 2, 2, 3, 3, 4, 4, 4, 4, 8, 8};
    return bytes[type - WaveformPcmI8];
}

// One PCM sample of the waveform type as a float. Odd types from 0x13 up are big-endian.
float PcmSample(u32 type, const u8* data) {
    const u32 size = PcmBytes(type);
    std::array<u8, 8> raw{};
    const bool big = type >= WaveformPcmI16L && (type & 1) != 0;
    for (u32 i = 0; i < size; ++i) {
        raw[i] = big ? data[size - 1 - i] : data[i];
    }
    switch (type) {
    case WaveformPcmI8:
        return static_cast<float>(static_cast<s8>(raw[0])) * (1.0f / 128.0f);
    case WaveformPcmU8:
        return (static_cast<float>(raw[0]) - 128.0f) * (1.0f / 128.0f);
    case 0x12:
    case 0x13:
        return static_cast<float>(Read<s16>(raw.data(), 0)) * (1.0f / 32768.0f);
    case 0x14:
    case 0x15: {
        const s32 value = static_cast<s32>(raw[0] << 8 | raw[1] << 16 | raw[2] << 24) >> 8;
        return static_cast<float>(value) * (1.0f / 8388608.0f);
    }
    case 0x16:
    case 0x17:
        return static_cast<float>(Read<s32>(raw.data(), 0)) * (1.0f / 2147483648.0f);
    case 0x18:
    case 0x19:
        return Read<float>(raw.data(), 0);
    default:
        return static_cast<float>(Read<double>(raw.data(), 0));
    }
}

void StartBlock(Sampler& sampler) {
    const OrbisNgs2WaveformBlock& block = sampler.blocks.front().block;
    sampler.offset = 0;
    sampler.skip = block.numSkipSamples;
    sampler.block_samples = 0;
    sampler.at9_frame = 0;
    sampler.vag_history = {};
    // A block starts on a superframe, and so must the decoder.
    if (sampler.at9) {
        static_cast<Atrac9Handle*>(sampler.at9)->Frame.IndexInSuperframe = 0;
    }
    sampler.state.user_data = block.userData;
}

// Moves the frames of the FIFO to its start.
void CompactFifo(Sampler& sampler, u32 channels) {
    for (u32 ch = 0; ch < channels; ++ch) {
        float* plane = &sampler.fifo[static_cast<size_t>(ch) * FifoFrames];
        std::memmove(plane, plane + sampler.fifo_read, sampler.fifo_count * sizeof(float));
    }
    sampler.fifo_read = 0;
}

// Appends decoded frames (a plane per channel in system.decode) to the FIFO of the voice, less
// the samples the block skips at its start and those past its sample count.
void PushFrames(System& system, Voice& voice, u32 count) {
    Sampler& sampler = *voice.sampler;
    const OrbisNgs2WaveformBlock& block = sampler.blocks.front().block;
    u32 first = std::min(sampler.skip, count);
    sampler.skip -= first;
    u32 keep = count - first;
    if (block.numSamples != 0) {
        keep = std::min(keep, block.numSamples - std::min(block.numSamples, sampler.block_samples));
    }
    sampler.block_samples += keep;
    sampler.state.decoded_samples += count;
    if (keep == 0) {
        return;
    }
    if (sampler.fifo_read + sampler.fifo_count + keep > FifoFrames) {
        CompactFifo(sampler, voice.channels);
    }
    keep = std::min(keep, FifoFrames - sampler.fifo_count);
    for (u32 ch = 0; ch < voice.channels; ++ch) {
        float* plane = &sampler.fifo[static_cast<size_t>(ch) * FifoFrames];
        std::memcpy(plane + sampler.fifo_read + sampler.fifo_count,
                    &system.decode[static_cast<size_t>(ch) * DecodeFrames + first],
                    keep * sizeof(float));
    }
    sampler.fifo_count += keep;
}

// Moves on from the finished block in front to its next repeat or the next block. Returns false
// when no data is left.
bool NextBlock(Sampler& sampler) {
    const OrbisNgs2WaveformBlock& block = sampler.blocks.front().block;
    if (block.numRepeats == 0xffffffff || sampler.repeats_done < block.numRepeats) {
        ++sampler.repeats_done;
        StartBlock(sampler);
        return true;
    }
    sampler.repeats_done = 0;
    sampler.blocks.erase(sampler.blocks.begin());
    if (sampler.blocks.empty()) {
        return false;
    }
    StartBlock(sampler);
    return true;
}

// Decodes the next codec frame of the voice into its FIFO. Returns false when no data is left.
bool DecodeSome(System& system, Voice& voice) {
    Sampler& sampler = *voice.sampler;
    if (sampler.blocks.empty()) {
        return false;
    }
    const QueuedBlock& queued = sampler.blocks.front();
    const OrbisNgs2WaveformBlock& block = queued.block;
    const u32 left = block.dataSize > sampler.offset ? block.dataSize - sampler.offset : 0;
    if (left == 0 || !queued.data ||
        (block.numSamples != 0 && sampler.block_samples >= block.numSamples)) {
        return NextBlock(sampler);
    }
    const u8* src = queued.data + block.dataOffset + sampler.offset;
    const u32 channels = voice.channels;
    float* decode = system.decode.data();
    sampler.state.waveform = src;
    if (sampler.format.waveformType == WaveformAtrac9) {
        const Atrac9CodecInfo& info = sampler.at9_info;
        int used = 0;
        if (info.frameSamples <= 0 || info.frameSamples > DecodeFrames ||
            static_cast<u32>(info.channels) != channels ||
            Atrac9DecodeF32(sampler.at9, src, static_cast<int>(left), decode, &used, 1) != 0 ||
            used <= 0) {
            // Data the decoder rejects: the block gives nothing more.
            sampler.offset = block.dataSize;
            return true;
        }
        // The decoder scales by 32767, the samples of the other types by 32768.
        const u32 total = channels * static_cast<u32>(info.frameSamples);
        for (u32 i = 0; i < total; ++i) {
            decode[i] *= 32767.0f / 32768.0f;
        }
        if (static_cast<u32>(info.frameSamples) != DecodeFrames) {
            // The planes of the decoder are a frame apart, those of PushFrames DecodeFrames
            // samples.
            for (u32 ch = channels; ch-- > 1;) {
                std::memmove(decode + ch * DecodeFrames, decode + ch * info.frameSamples,
                             info.frameSamples * sizeof(float));
            }
        }
        sampler.offset += static_cast<u32>(used);
        if (++sampler.at9_frame == static_cast<u32>(info.framesInSuperframe)) {
            // The rest of a superframe is padding.
            const u32 size = static_cast<u32>(info.superframeSize);
            sampler.offset = (sampler.offset + size - 1) / size * size;
            sampler.at9_frame = 0;
            sampler.state.decoded_size += size;
        }
        PushFrames(system, voice, static_cast<u32>(info.frameSamples));
        if (sampler.at9_frame != 0 && block.numSamples != 0 &&
            sampler.block_samples >= block.numSamples) {
            // The block ends inside a superframe, which counts as decoded whole.
            sampler.state.decoded_size += static_cast<u32>(info.superframeSize);
            sampler.at9_frame = 0;
        }
    } else if (sampler.format.waveformType == WaveformVag) {
        // Frames of 16 bytes and 28 samples, one per channel in turn. The predictor index is
        // the high nibble of byte 0 with the high nibble of byte 1 above it; flag 7 in the low
        // nibble of byte 1 is a silent frame.
        if (left < 16 * channels) {
            sampler.offset = block.dataSize;
            return true;
        }
        for (u32 ch = 0; ch < channels; ++ch) {
            const u8* frame = src + 16 * ch;
            const u32 shift = frame[0] & 15;
            const u32 flag = frame[1] & 15;
            const u32 index = (frame[0] >> 4) | (frame[1] & 0xf0);
            const s16* coefs = VagCoefs[index < 128 ? index : 0];
            auto& history = sampler.vag_history[ch];
            for (u32 i = 0; i < 28; ++i) {
                float sample = 0.0f;
                if (flag < 7) {
                    const u32 nibble = (frame[2 + i / 2] >> ((i & 1) * 4)) & 15;
                    const s32 code = static_cast<s16>(nibble << 12) >> shift;
                    sample = static_cast<float>(code) * (1.0f / 32768.0f);
                    for (u32 tap = 0; tap < 4; ++tap) {
                        sample += history[tap] * (static_cast<float>(coefs[tap]) / 8192.0f);
                    }
                }
                history = {sample, history[0], history[1], history[2]};
                decode[ch * DecodeFrames + i] = sample;
            }
        }
        sampler.offset += 16 * channels;
        sampler.state.decoded_size += 16 * channels;
        PushFrames(system, voice, 28);
    } else if (IsPcm(sampler.format.waveformType)) {
        const u32 bytes = PcmBytes(sampler.format.waveformType);
        const u32 frames = std::min<u32>(left / (bytes * channels), DecodeFrames);
        if (frames == 0) {
            sampler.offset = block.dataSize;
            return true;
        }
        for (u32 i = 0; i < frames; ++i) {
            for (u32 ch = 0; ch < channels; ++ch) {
                decode[ch * DecodeFrames + i] =
                    PcmSample(sampler.format.waveformType, src + (i * channels + ch) * bytes);
            }
        }
        sampler.offset += frames * bytes * channels;
        sampler.state.decoded_size += frames * bytes * channels;
        PushFrames(system, voice, frames);
    } else {
        // A type the mixer does not decode: silence for as long as the block says.
        sampler.offset = block.dataSize;
    }
    return true;
}

// The weights of the pitch converter: a sinc under a Hann window four frames wide, each set
// scaled to add up to one.
const std::array<std::array<float, PitchTaps>, PitchPhases>& PitchWeights() {
    static const auto weights = [] {
        std::array<std::array<float, PitchTaps>, PitchPhases> table{};
        const double pi = 3.14159265358979323846;
        for (u32 phase = 0; phase < PitchPhases; ++phase) {
            const double t = static_cast<double>(phase) / PitchPhases;
            const std::array<double, PitchTaps> distance = {1.0 + t, t, 1.0 - t, 2.0 - t};
            std::array<double, PitchTaps> raw{};
            double sum = 0.0;
            for (u32 tap = 0; tap < PitchTaps; ++tap) {
                const double x = distance[tap];
                const double sinc = x == 0.0 ? 1.0 : std::sin(pi * x) / (pi * x);
                raw[tap] = sinc * 0.5 * (1.0 + std::cos(pi * x / 2.0));
                sum += raw[tap];
            }
            for (u32 tap = 0; tap < PitchTaps; ++tap) {
                table[phase][tap] = static_cast<float>(raw[tap] / sum);
            }
        }
        return table;
    }();
    return weights;
}

} // namespace

void ResetDecode(Sampler& sampler) {
    sampler.blocks.clear();
    sampler.more_follow = false;
    sampler.offset = 0;
    sampler.repeats_done = 0;
    sampler.skip = 0;
    sampler.block_samples = 0;
    sampler.at9_frame = 0;
    // The pitch converter starts with silence behind the first frame.
    if (!sampler.fifo.empty()) {
        for (size_t at = 0; at < sampler.fifo.size(); at += FifoFrames) {
            std::fill_n(sampler.fifo.begin() + at, PitchTaps, 0.0f);
        }
    }
    sampler.fifo_read = 0;
    sampler.fifo_count = PitchTaps;
    sampler.phase = 0;
    sampler.state = {};
}

void SetupSampler(Voice& voice, const void* param) {
    // A setup leaves nothing of the last use: no patches, no envelope, no filters.
    voice.ports = {};
    voice.envelope = {};
    voice.filters = {};
    if (!voice.sampler) {
        voice.sampler = std::make_unique<Sampler>();
    }
    Sampler& sampler = *voice.sampler;
    sampler.format = Read<OrbisNgs2WaveformFormat>(param, 8);
    sampler.pitch = 1.0f;
    voice.channels = std::clamp<u32>(sampler.format.numChannels, 1, MaxChannels);
    sampler.fifo.assign(static_cast<size_t>(voice.channels) * FifoFrames, 0.0f);
    ResetDecode(sampler);
    sampler.at9_info = {};
    if (sampler.format.waveformType == WaveformAtrac9) {
        // The configuration word holds the four configuration bytes, first byte highest.
        std::array<u8, 4> config = {
            static_cast<u8>(sampler.format.configData >> 24),
            static_cast<u8>(sampler.format.configData >> 16),
            static_cast<u8>(sampler.format.configData >> 8),
            static_cast<u8>(sampler.format.configData),
        };
        if (sampler.at9) {
            Atrac9ReleaseHandle(sampler.at9);
        }
        sampler.at9 = Atrac9GetHandle();
        if (Atrac9InitDecoder(sampler.at9, config.data()) == 0) {
            Atrac9GetCodecInfo(sampler.at9, &sampler.at9_info);
        }
    }
}

void AddBlocks(Voice& voice, const void* param) {
    if (!voice.sampler) {
        return;
    }
    Sampler& sampler = *voice.sampler;
    const u8* data = Read<const u8*>(param, 8);
    const u32 flags = Read<u32>(param, 0x10);
    const u32 count = Read<u32>(param, 0x14);
    const auto* blocks = Read<const OrbisNgs2WaveformBlock*>(param, 0x18);
    sampler.more_follow = (flags & 1) != 0;
    const bool idle = sampler.blocks.empty();
    for (u32 i = 0; blocks && i < count; ++i) {
        sampler.blocks.push_back({blocks[i], data});
    }
    if (idle && !sampler.blocks.empty()) {
        StartBlock(sampler);
    }
}

// One grain of the sampler voice into system.out at the rate of the system. Returns false when
// its data has run out before the grain was full.
bool RenderSampler(System& system, Voice& voice) {
    Sampler& sampler = *voice.sampler;
    const u32 grain = system.grain;
    const u32 rate =
        sampler.format.sampleRate != 0 ? sampler.format.sampleRate : system.sample_rate;
    // Frames stepped for each sample made, in 2.14 fixed point.
    const float ratio = sampler.pitch * 16384.0f * static_cast<float>(rate) /
                        static_cast<float>(system.sample_rate);
    const u32 step = ratio > 0.0f ? static_cast<u32>(std::min(ratio, 65535.0f)) : 0;
    // The FIFO starts with the four frames before the position: the grain reads those and the
    // frames it steps over.
    const u32 advance = (step * grain + sampler.phase) >> 14;
    bool data_left = true;
    while (sampler.fifo_count < PitchTaps + advance && data_left) {
        data_left = DecodeSome(system, voice);
    }
    const u32 have = sampler.fifo_count;
    if (have < PitchTaps + advance) {
        // Silence stands in for the frames the data did not have.
        if (sampler.fifo_read + PitchTaps + advance > FifoFrames) {
            CompactFifo(sampler, voice.channels);
        }
        for (u32 ch = 0; ch < voice.channels; ++ch) {
            float* plane = &sampler.fifo[static_cast<size_t>(ch) * FifoFrames + sampler.fifo_read];
            std::fill(plane + have, plane + PitchTaps + advance, 0.0f);
        }
        sampler.fifo_count = PitchTaps + advance;
    }
    const auto& weights = PitchWeights();
    for (u32 ch = 0; ch < voice.channels; ++ch) {
        const float* plane =
            &sampler.fifo[static_cast<size_t>(ch) * FifoFrames + sampler.fifo_read];
        float* out = &system.out[static_cast<size_t>(ch) * grain];
        u32 position = sampler.phase;
        for (u32 i = 0; i < grain; ++i) {
            const float* frames = plane + (position >> 14);
            const auto& weight = weights[(position >> 5) & (PitchPhases - 1)];
            out[i] = frames[0] * weight[0] + frames[1] * weight[1] + frames[2] * weight[2] +
                     frames[3] * weight[3];
            position += step;
        }
    }
    sampler.fifo_read += advance;
    sampler.fifo_count -= advance;
    sampler.phase = (step * grain + sampler.phase) & (PitchOne - 1);
    // Out of data: the voice is over, unless the game said more blocks follow.
    return data_left || have >= PitchTaps + advance || sampler.more_follow;
}

} // namespace Libraries::Ngs2::Mixer
