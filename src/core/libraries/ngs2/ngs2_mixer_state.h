// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>
#include "common/types.h"
#include "core/libraries/ngs2/ngs2.h"
#include "core/libraries/ngs2/ngs2_mixer.h"

extern "C" {
#include <libatrac9.h>
}

// What the files of the mixer share: the state of its systems, racks and voices.
namespace Libraries::Ngs2::Mixer {

constexpr u32 MaxChannels = 8;
// The channel of the low frequency effects.
constexpr u32 LfeChannel = 3;
constexpr u32 MaxPorts = 16;
constexpr u32 MaxMatrixLevels = MaxChannels * MaxChannels;
constexpr u32 MaxFilters = 16;
constexpr u32 MaxEnvelopePoints = 8;
// Frames in one decoded piece: the size of a plane of System::decode.
constexpr int DecodeFrames = 256;

// Voice state flags as the game reads them.
enum StateFlag : u32 {
    StateInUse = 0x1,
    StatePlaying = 0x2,
    StatePaused = 0x4,
    StateStopped = 0x8,
};

// What an event does to the grain it is applied in.
enum class Transition : u32 {
    None,
    // Fades out over the last samples of the grain: the voice pauses after it.
    FadeOutTail,
    // Fades in over the first samples of the grain: the voice resumes.
    FadeIn,
    // Fades out over the first samples of the grain and is silent after them: the voice ends.
    FadeOutHead,
};

struct SamplerState {
    u32 flags;
    float envelope_height;
    float peak_height;
    u32 reserved;
    u64 decoded_samples;
    u64 decoded_size;
    u64 user_data;
    const void* waveform;
};

template <typename T>
T Read(const void* base, size_t offset) {
    T value;
    std::memcpy(&value, static_cast<const u8*>(base) + offset, sizeof(T));
    return value;
}

struct Port {
    Voice* dest{};
    u32 input{};
    float volume{1.0f};
    s32 matrix{};
    // The volume of the last render, which a grain runs from. A port just patched has none.
    float last_volume{1.0f};
    bool fresh{true};
};

struct Matrix {
    u32 count{};
    std::array<float, MaxMatrixLevels> levels{};
    // The levels of the last render, as last_volume of a port.
    std::array<float, MaxMatrixLevels> last_levels{};
};

// A filter of a voice: two poles and two zeros, shaped by the type the game picks.
struct Filter {
    // Where in the voice it runs: 0 on its source, 1 after its effects, 2 and up on the way out
    // of a port.
    u32 location{};
    u32 type{};
    // The channels it leaves alone.
    u32 skip_channels{};
    // Type 0x20 takes the five coefficients themselves here.
    std::array<float, 5> values{};
    bool set{};
    // The values changed: the coefficients are due.
    bool changed{};
    // The voice started: the history is void.
    bool restart{};
    // What the output takes of the input, the two inputs before it and the two outputs before.
    std::array<float, 5> coefs{1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    // For each channel the last input, the one before, the last output, the one before.
    std::array<std::array<float, 4>, MaxChannels> history{};
};

// The compressor of a mixing voice: above the threshold the level rises by the ratio only.
struct Compressor {
    // Bit 0 turns it off, bit 1 measures the level as a mean and not as a peak, bit 3 keeps the
    // fourth channel (the low frequency effects) apart from the others.
    u32 flags{};
    float threshold{};
    float ratio{};
    // The part of the threshold below it over which the ratio sets in.
    float knee{};
    float attack_time{};
    float release_time{};
    // The gain after it.
    float level{};
    bool set{};
    bool changed{};
    bool restart{};
    // What is left of a gain step after one sample, on the way down and on the way up.
    float attack{};
    float release{};
    std::array<float, MaxChannels> gain{};
};

// What a mastering voice does to its mix on the way to the buffer of the game.
struct Mastering {
    // The buffer of the render call it writes.
    u32 output{};
    // The low pass on the low frequency effects channel: four poles in two steps.
    bool lfe_filter{};
    u32 lfe_frequency{120};
    bool lfe_changed{};
    std::array<std::array<float, 5>, 2> lfe_coefs{};
    std::array<std::array<float, 4>, 2> lfe_history{};
    // The gain of each channel, and that of the last render, which a grain runs from.
    std::array<float, MaxChannels> gain{};
    std::array<float, MaxChannels> last_gain{};
    bool restart{};
};

constexpr u32 ReverbTaps = 5;
constexpr u32 ReverbCombs = 16;
constexpr u32 ReverbStages = 4;
constexpr u32 DelayTaps = 8;

// One of the loops of the late reverb: a delay line that feeds itself, quieter and duller each
// turn.
struct ReverbComb {
    u32 offset{};
    u32 length{};
    u32 pos{};
    // What a turn of the line keeps.
    float feedback{};
    // The low pass of the loop: what it takes of the line and of its own last value.
    std::array<float, 2> damp{};
    // What a turn takes of the line itself and of its low pass.
    std::array<float, 2> blend{};
    // What the line takes of the input and of the input before it.
    std::array<float, 2> shape{};
    float damp_state{};
    float last_input{};
};

// One of the all-pass steps that smear the late reverb of a channel.
struct ReverbStage {
    u32 offset{};
    u32 length{};
    u32 pos{};
    float gain{};
};

// The reverb of a reverb voice. Its input goes as one channel through a delay line with five
// taps: four are the early reflections, the fifth feeds sixteen loops, the late reverb. Each
// output channel takes the early reflections and its own mix of the loops, smeared.
struct Reverb {
    // What the game asked for, within the bounds the reverb takes; the levels as gains.
    float wet{};
    float dry{};
    float room{};
    float room_hf{};
    u32 pattern{};
    float decay_time{};
    float decay_hf_ratio{};
    float reflections{};
    float reflections_delay{};
    float reverb{};
    float reverb_delay{};
    float diffusion{};
    float density{};
    float hf_reference{};
    // The values changed: the next render fades from the old early reflections to the new and
    // shapes the rest anew.
    bool changed{};
    // The voice started: the lines are void.
    bool restart{};

    std::vector<float> early_line;
    u32 early_pos{};
    bool early_on{};
    std::array<u32, ReverbTaps> early_delay{};
    std::array<float, ReverbTaps> early_gain{};
    // The gains of the early reflections and of the late reverb on the way out.
    float early_level{1.0f};
    float late_level{1.0f};
    // The density the loops were last sized for.
    float last_density{};
    std::array<ReverbComb, ReverbCombs> combs{};
    std::vector<float> comb_line;
    std::array<std::array<ReverbStage, ReverbStages>, MaxChannels> stages{};
    std::array<std::vector<float>, MaxChannels> stage_lines;
    // The low pass of the room on the way out.
    Filter room_filter;
    // The gains of the last render: a grain runs from them to those of now.
    std::array<float, MaxChannels> last_wet{};
    std::array<float, MaxChannels> last_dry{};
    std::vector<float> work;
};

// The delay of a delay voice. Each channel but the low frequency effects has its own line: up to
// eight taps, low passed, mix with the input on the way out and feed the line again.
struct Delay {
    // What the rack option allows: the most taps, and the longest time in milliseconds.
    u32 max_taps{};
    float max_time{};
    // What the game asked for, within the bounds the delay takes.
    bool set{};
    float dry{};
    float wet{};
    float level{};
    float feedback{};
    float cutoff{};
    u32 taps{};
    std::array<float, DelayTaps> tap_level{};
    std::array<float, DelayTaps> tap_time{};
    std::array<float, MaxChannels> input_gain{};
    // The channels that pass untouched, a bit per channel.
    u32 skip_channels{};
    bool low_pass{};
    // The values changed: the next render places the taps anew.
    bool changed{};
    // The voice started: the lines are void.
    bool restart{};

    // The lines, one after the other, and where each channel writes next.
    u32 length{};
    std::vector<float> lines;
    std::array<u32, MaxChannels> pos{};
    std::array<u32, DelayTaps> tap_delay{};
    // The share of the taps that goes back into the line.
    float feed{};
    // The low pass of the taps: its pole and its last output per channel.
    float pole{};
    std::array<float, MaxChannels> low_state{};
    std::vector<float> work;
};

struct QueuedBlock {
    OrbisNgs2WaveformBlock block;
    const u8* data;
};

struct Envelope {
    std::array<OrbisNgs2EnvelopePoint, MaxEnvelopePoints> points{};
    u32 forward{};
    u32 release{};
    // The game gave the voice an envelope, which shapes it and ends it after a stop.
    bool set{};
    // Playback: the point being run, the samples done of it, the height it started from.
    u32 point{};
    u32 done{};
    float from{};
    float height{1.0f};
    bool releasing{};
};

struct Sampler {
    OrbisNgs2WaveformFormat format{};
    float pitch{1.0f};
    std::vector<QueuedBlock> blocks;
    // The game marked the last block list as one that more blocks follow.
    bool more_follow{};
    u32 offset{};
    u32 repeats_done{};
    u32 skip{};
    u32 block_samples{};
    void* at9{};
    Atrac9CodecInfo at9_info{};
    u32 at9_frame{};
    std::array<std::array<float, 4>, MaxChannels> vag_history{};
    // Decoded frames, one plane of FifoFrames per channel.
    std::vector<float> fifo;
    u32 fifo_read{};
    u32 fifo_count{};
    // The fraction of the position between two frames, in 2.14 fixed point.
    u32 phase{};
    SamplerState state{};
};

struct Voice {
    Rack* rack{};
    u32 index{};
    u32 flags{};
    u32 requests{};
    u32 channels{2};
    std::array<Port, MaxPorts> ports{};
    std::vector<Matrix> matrices;
    Envelope envelope;
    std::array<Filter, MaxFilters> filters{};
    Compressor compressor;
    // Mixing voices: what the voices patched to this one sent in this render, a plane per channel.
    std::vector<float> input;
    u32 pending{};
    bool processed{};
    // The voice renders in this render, and how the events applied in it shape the grain.
    bool active{};
    Transition transition{};
    // The events being applied in this render.
    u32 events{};
    // The effect handler of the game and its three values.
    OrbisNgs2UserFxProcessHandler fx{};
    std::array<u64, 3> fx_data{};
    bool fx_first{};
    // A mixing voice the game has controlled renders, in use or not, until an event ends it.
    bool linked{};
    Mastering mastering;
    std::unique_ptr<Sampler> sampler;
    std::unique_ptr<Reverb> reverb;
    std::unique_ptr<Delay> delay;
};

struct Rack {
    System* system{};
    u32 id{};
    u32 max_ports{};
    std::vector<Voice> voices;
};

struct System {
    std::mutex mutex;
    u32 sample_rate{};
    u32 grain{};
    std::vector<Rack*> racks;
    // The voice being rendered, a plane per channel, and its envelope gain per sample.
    std::vector<float> out;
    std::vector<float> gain;
    std::vector<float> decode;
};

// ngs2_mixer_sampler.cpp
void ResetDecode(Sampler& sampler);
void SetupSampler(Voice& voice, const void* param);
void AddBlocks(Voice& voice, const void* param);
bool RenderSampler(System& system, Voice& voice);

// ngs2_mixer_effects.cpp
void ResetEnvelope(Envelope& envelope);
void SetEnvelope(Envelope& envelope, const void* param);
void SetFilter(Voice& voice, const void* param);
void RunFilter(Filter& filter, float* planes, u32 channels, u32 grain);
void RunFilters(System& system, Voice& voice, u32 location, float* planes);
void RunCompressor(System& system, Voice& voice, u32 channels);
bool RunEnvelope(System& system, Voice& voice);

// ngs2_mixer_reverb.cpp
void SetReverb(Reverb& reverb, const void* param);
void SetDelay(Delay& delay, const void* param);
std::unique_ptr<Reverb> MakeReverb(u32 sample_rate, u32 size);
void RunReverb(System& system, Voice& voice);
std::unique_ptr<Delay> MakeDelay(const void* option);
void RunDelay(System& system, Voice& voice);

} // namespace Libraries::Ngs2::Mixer
