// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include "core/libraries/ngs2/ngs2_mixer_state.h"

namespace Libraries::Ngs2::Mixer {

namespace {

// The modules a custom rack is made of.
enum ModuleId : u32 {
    ModuleDelay = 0x1d,
};

// A level in hundredths of a decibel as a gain.
float MillibelGain(float millibel) {
    if (millibel < -10000.0f) {
        return 0.0f;
    }
    return static_cast<float>(std::pow(10.0, static_cast<double>(millibel * 0.00049999997f)));
}

// The early reflection patterns the game picks from: when the three reflections after the first
// arrive, in milliseconds, and the gains of the four.
constexpr std::array<std::array<float, 4>, 8> EarlyTimes{{
    {0.0f, 11.0f, 23.0f, 35.0f},
    {0.0f, 14.75f, 26.55f, 38.03f},
    {0.0f, 6.0f, 17.0f, 29.0f},
    {0.0f, 8.0f, 20.0f, 53.0f},
    {0.0f, 11.0f, 17.0f, 30.0f},
    {0.0f, 16.0f, 30.0f, 55.0f},
    {0.0f, 20.0f, 29.0f, 40.0f},
    {0.0f, 37.0f, 47.0f, 62.0f},
}};
constexpr std::array<std::array<float, 4>, 8> EarlyGains{{
    {0.7f, 0.4f, 0.134f, 0.1f},
    {0.7f, 0.4f, 0.3f, 0.1f},
    {0.7f, 0.45f, -0.6f, 0.2f},
    {0.7f, 0.55f, -0.6f, 0.2f},
    {0.7f, -0.45f, 0.6f, 0.3f},
    {0.7f, 0.7f, 0.7f, 0.4f},
    {0.7f, 0.7f, -0.4f, 0.3f},
    {0.7f, 0.7f, -0.4f, 0.4f},
}};
// The lengths of the loops of the late reverb at full density, in milliseconds.
constexpr std::array<float, ReverbCombs> CombTimes{
    22.01f, 23.25f, 24.75f, 26.6f,  28.25f, 29.63f, 31.06f, 32.44f,
    33.69f, 34.95f, 36.29f, 37.65f, 38.99f, 40.35f, 41.67f, 43.05f,
};
// The loops each channel mixes, a bit per loop. The fourth channel, the low frequency effects,
// takes no reverb.
constexpr std::array<u32, MaxChannels> CombSets{
    0xaaaa, 0x5555, 0xcccc, 0x3333, 0x0ff0, 0x9ab2, 0x3c3c, 0x399c,
};
// The lengths of the all-pass steps in milliseconds, and the samples each channel has less.
constexpr std::array<float, ReverbStages> StageTimes{11.58f, 9.19f, 7.1f, 4.69f};
constexpr std::array<std::array<s32, ReverbStages>, MaxChannels> StageTrims{{
    {0, -32, -6, -11},
    {-10, -5, 0, -34},
    {-8, -3, -33, -5},
    {-7, -9, -5, -8},
    {-33, -8, -8, 0},
    {-11, -21, -10, -7},
    {-9, -10, -27, -3},
    {-6, -11, -9, -24},
}};

// Places the five taps of the early reflections.
void ShapeEarly(Reverb& reverb, float rate) {
    const s32 length = static_cast<s32>(reverb.early_line.size());
    const u32 pattern = reverb.pattern < 8 ? reverb.pattern : reverb.pattern - 8;
    const auto& times = EarlyTimes[pattern];
    const auto& gains = EarlyGains[pattern];
    const s32 first = std::min(
        static_cast<s32>(reverb.reflections_delay * rate * 1000.0f * 0.001f + 0.5f), length);
    s32 late = std::min(
        static_cast<s32>(
            (reverb.reflections_delay + reverb.reverb_delay) * rate * 1000.0f * 0.001f + 0.5f),
        length);
    // The patterns from 8 on are the first eight with the line to themselves.
    if (reverb.pattern >= 8) {
        late = length;
    }
    // The reflections end where the late reverb starts: a pattern too long for that is squeezed.
    const s32 span = static_cast<s32>(rate * times[3] * 0.001f + 0.5f);
    const float squeeze =
        late < first + span ? static_cast<float>(late - first) / static_cast<float>(span) : 1.0f;
    reverb.early_delay[0] = first;
    reverb.early_gain[0] = gains[0];
    u32 last = first;
    for (u32 tap = 1; tap < 4; ++tap) {
        const u32 delay = static_cast<s32>(squeeze * times[tap] * rate * 0.001f + 0.5f) + first;
        reverb.early_delay[tap] = delay;
        // Two reflections at one time: the later one is off.
        reverb.early_gain[tap] = delay != last ? gains[tap] : 0.0f;
        last = delay;
    }
    reverb.early_delay[4] = std::min(
        first + static_cast<s32>(reverb.reverb_delay * rate * 1000.0f * 0.001f + 0.5f), length);
    reverb.early_gain[4] = 1.0f;
    reverb.early_on = true;
}

// The taps of the early reflections over the input: four into direct, the fifth into feed. If
// write is true, the input goes into the line after them.
void RunEarly(Reverb& reverb, float* direct, float* feed, const float* in, u32 grain, bool write) {
    std::fill_n(direct, grain, 0.0f);
    std::fill_n(feed, grain, 0.0f);
    const u32 length = static_cast<u32>(reverb.early_line.size());
    float* line = reverb.early_line.data();
    for (u32 tap = 0; reverb.early_on && tap < ReverbTaps; ++tap) {
        float* out = tap == ReverbTaps - 1 ? feed : direct;
        const float gain = reverb.early_gain[tap];
        // The first samples come off the line, the rest out of this grain.
        const u32 old = std::min(reverb.early_delay[tap], grain);
        u32 at = (reverb.early_pos + length - reverb.early_delay[tap]) % length;
        for (u32 i = 0; i < old; ++i) {
            out[i] += line[at] * gain;
            at = at + 1 == length ? 0 : at + 1;
        }
        for (u32 i = old; i < grain; ++i) {
            out[i] += in[i - old] * gain;
        }
    }
    if (!write) {
        return;
    }
    for (u32 i = grain > length ? grain - length : 0; i < grain; ++i) {
        line[reverb.early_pos] = in[i];
        reverb.early_pos = reverb.early_pos + 1 == length ? 0 : reverb.early_pos + 1;
    }
}

// Sizes and tunes the loops of the late reverb. If clear is true, their lines start empty.
void ShapeLate(Reverb& reverb, float rate, bool clear) {
    // A lower density shortens the loops, down to a quarter.
    const float spread = reverb.density * -3.0f / 100.0f + 4.0f;
    const float ratio = reverb.decay_hf_ratio;
    u32 offset = 0;
    for (u32 i = 0; i < ReverbCombs; ++i) {
        ReverbComb& comb = reverb.combs[i];
        comb.length = static_cast<u32>(rate * CombTimes[i] / spread * 0.001f + 0.5f) | 1;
        comb.offset = offset;
        offset += comb.length;
        if (clear) {
            std::fill_n(&reverb.comb_line[comb.offset], comb.length, 0.0f);
        }
        if (comb.length < comb.pos) {
            comb.pos = 0;
        }
        // A turn of the loop loses what brings it down 60 dB over the decay time.
        comb.feedback =
            std::pow(10.0f, static_cast<float>(comb.length) / rate / reverb.decay_time * -3.0f);
        if (ratio > 1.0f) {
            // The highs outlast the lows: the lows get a fixed low pass on top of the line.
            const float high = std::pow(10.0f, (ratio - 1.0f) * std::log10(comb.feedback));
            comb.damp = {0.0506209731f, 0.949379027f};
            comb.blend = {1.0f, 1.0f - high};
        } else {
            float bend = ratio * ratio;
            if (ratio < 0.8f) {
                bend = (0.8f - ratio) * -0.857142925f + 0.8f;
                bend *= bend;
            }
            const float keep =
                std::min(std::log10(comb.feedback) * 2.30258512f * 0.25f * (1.0f - 1.0f / bend),
                         0.99977994f);
            comb.damp = {1.0f - keep, keep};
            comb.blend = {0.0f, 1.0f};
        }
        const float root = std::sqrt(ratio);
        const float tilt = (1.0f - root) / (root + 1.0f);
        comb.shape = {tilt / (1.0f - tilt) + 1.0f, -tilt / (1.0f - tilt)};
    }
}

void RunComb(ReverbComb& comb, float* line, const float* in, float* out, u32 grain) {
    line += comb.offset;
    for (u32 i = 0; i < grain; ++i) {
        const float shaped = in[i] * comb.shape[0] + comb.last_input * comb.shape[1];
        comb.last_input = in[i];
        const float delayed = line[comb.pos];
        comb.damp_state = delayed * comb.damp[0] + comb.damp_state * comb.damp[1];
        const float turn =
            (delayed * comb.blend[0] + comb.damp_state * comb.blend[1]) * comb.feedback;
        line[comb.pos] = shaped + turn;
        out[i] = turn;
        comb.pos = comb.pos + 1 >= comb.length ? 0 : comb.pos + 1;
    }
}

// Runs N loops side by side, each inside its own line. out holds a grain for each loop.
template <u32 N>
void RunCombs(ReverbComb* combs, float* line, const float* in, float* out, u32 grain) {
    // Copies the stores cannot change, so they stay in registers.
    std::array<float*, N> lines;
    std::array<u32, N> pos;
    std::array<u32, N> length;
    std::array<float, N> feedback;
    std::array<float, N> damp0;
    std::array<float, N> damp1;
    std::array<float, N> blend0;
    std::array<float, N> blend1;
    std::array<float, N> shape0;
    std::array<float, N> shape1;
    std::array<float, N> damp_state;
    std::array<float, N> last_input;
    for (u32 k = 0; k < N; ++k) {
        const ReverbComb& comb = combs[k];
        lines[k] = line + comb.offset;
        pos[k] = comb.pos;
        length[k] = comb.length;
        feedback[k] = comb.feedback;
        damp0[k] = comb.damp[0];
        damp1[k] = comb.damp[1];
        blend0[k] = comb.blend[0];
        blend1[k] = comb.blend[1];
        shape0[k] = comb.shape[0];
        shape1[k] = comb.shape[1];
        damp_state[k] = comb.damp_state;
        last_input[k] = comb.last_input;
    }
    for (u32 i = 0; i < grain;) {
        // A run up to the end of the grain or of a line.
        u32 run = grain - i;
        for (u32 k = 0; k < N; ++k) {
            run = std::min(run, length[k] - pos[k]);
        }
        for (u32 j = 0; j < run; ++j) {
            const float input = in[i + j];
            for (u32 k = 0; k < N; ++k) {
                const float shaped = input * shape0[k] + last_input[k] * shape1[k];
                last_input[k] = input;
                float* at = lines[k] + pos[k] + j;
                const float delayed = *at;
                damp_state[k] = delayed * damp0[k] + damp_state[k] * damp1[k];
                const float turn = (delayed * blend0[k] + damp_state[k] * blend1[k]) * feedback[k];
                *at = shaped + turn;
                out[static_cast<size_t>(k) * grain + i + j] = turn;
            }
        }
        for (u32 k = 0; k < N; ++k) {
            pos[k] += run;
            pos[k] = pos[k] >= length[k] ? 0 : pos[k];
        }
        i += run;
    }
    for (u32 k = 0; k < N; ++k) {
        combs[k].pos = pos[k];
        combs[k].damp_state = damp_state[k];
        combs[k].last_input = last_input[k];
    }
}

// Sizes the all-pass steps of a channel.
void ShapeStages(Reverb& reverb, u32 ch, float rate) {
    u32 offset = 0;
    for (u32 s = 0; s < ReverbStages; ++s) {
        ReverbStage& stage = reverb.stages[ch][s];
        const s32 length = static_cast<s32>(rate * StageTimes[s] * 0.001f + 0.5f);
        stage.offset = offset;
        offset += length;
        stage.length = length + StageTrims[ch][s];
        stage.gain = reverb.diffusion * 0.005f;
    }
}

void RunStages(Reverb& reverb, u32 ch, float* samples, u32 grain) {
    for (ReverbStage& stage : reverb.stages[ch]) {
        float* line = &reverb.stage_lines[ch][stage.offset];
        // Copies the stores cannot change, so they stay in registers.
        const float gain = stage.gain;
        const u32 length = stage.length;
        u32 pos = stage.pos;
        for (u32 i = 0; i < grain;) {
            // A run up to the end of the grain or of the line has no sample that waits for
            // another. A place past the end takes one sample, and the line starts over.
            const u32 run = pos < length ? std::min(grain - i, length - pos) : 1;
            float* at = line + pos;
            float* to = samples + i;
            for (u32 j = 0; j < run; ++j) {
                const float delayed = at[j];
                const float in = delayed * gain + to[j];
                at[j] = in;
                to[j] = delayed - gain * in;
            }
            pos += run;
            pos = pos >= length ? 0 : pos;
            i += run;
        }
        stage.pos = pos;
    }
}

// The samples of from into to, under a gain that runs from first to last over the grain. If add
// is true, they add to what to holds.
void Ramp(const float* from, float* to, u32 grain, float first, float last, bool add) {
    const float slope = (last - first) / static_cast<float>(grain);
    for (u32 i = 0; i < grain; ++i) {
        const float value = from[i] * (first + slope * static_cast<float>(i));
        to[i] = add ? to[i] + value : value;
    }
}

// Places the taps of the delay and tunes its low pass.
void ShapeDelay(Delay& delay, float rate, u32 grain) {
    float sum = 0.0f;
    for (u32 tap = 0; tap < delay.taps; ++tap) {
        // A tap reaches back a grain at the least: the line takes the grain after the taps read.
        delay.tap_delay[tap] =
            std::max(static_cast<u32>(rate * delay.tap_time[tap] * 0.001f + 0.5f), grain);
        sum += std::abs(delay.tap_level[tap]);
    }
    // Taps louder than one together feed back that much less.
    delay.feed = delay.feedback / std::max(sum, 1.0f);
    if (delay.low_pass) {
        const float turn = 2.0f - std::cos(delay.cutoff * 6.2831855f / rate);
        delay.pole = turn - std::sqrt(turn * turn - 1.0f);
    }
}

} // namespace

// The reverb values of the game: wet and dry gains, then the values of an I3DL2 reverb.
void SetReverb(Reverb& reverb, const void* param) {
    reverb.wet = std::clamp(Read<float>(param, 0x8), 0.0f, 1.0f);
    reverb.dry = std::clamp(Read<float>(param, 0xc), 0.0f, 1.0f);
    reverb.room = std::min(MillibelGain(static_cast<float>(Read<s32>(param, 0x10))), 1.0f);
    reverb.room_hf =
        MillibelGain(static_cast<float>(std::clamp(Read<s32>(param, 0x14), -10000, 0)));
    const u32 pattern = Read<u32>(param, 0x18);
    reverb.pattern = pattern < 16 ? pattern : 0;
    reverb.decay_time = std::clamp(Read<float>(param, 0x1c), 0.1f, 20.0f);
    reverb.decay_hf_ratio = std::clamp(Read<float>(param, 0x20), 0.01f, 2.0f);
    reverb.reflections =
        MillibelGain(static_cast<float>(std::clamp(Read<s32>(param, 0x24), -10000, 1000)));
    reverb.reflections_delay = std::clamp(Read<float>(param, 0x28), 0.0f, 0.3f);
    // The late reverb sits 24 dB below the level asked for.
    reverb.reverb =
        MillibelGain(static_cast<float>(std::clamp(Read<s32>(param, 0x2c), -10000, 2000) - 2400));
    reverb.reverb_delay = std::clamp(Read<float>(param, 0x30), 0.0f, 0.1f);
    reverb.diffusion = std::clamp(Read<float>(param, 0x34), 0.0f, 100.0f);
    reverb.density = std::clamp(Read<float>(param, 0x38), 0.0f, 100.0f);
    reverb.hf_reference = std::clamp(Read<float>(param, 0x3c), 20.0f, 20000.0f);
    reverb.changed = true;
}

// The delay values of the game, the tap times in milliseconds. More taps than the rack allows
// change nothing.
void SetDelay(Delay& delay, const void* param) {
    const u32 taps = Read<u32>(param, 0x1c);
    if (taps > delay.max_taps) {
        return;
    }
    delay.dry = std::clamp(Read<float>(param, 0x8), 0.0f, 1.0f);
    delay.wet = std::clamp(Read<float>(param, 0xc), -1.0f, 1.0f);
    delay.level = std::clamp(Read<float>(param, 0x10), 0.0f, 1.0f);
    delay.feedback = std::clamp(Read<float>(param, 0x14), -1.0f, 1.0f);
    delay.cutoff = std::clamp(Read<float>(param, 0x18), 0.0f, 24000.0f);
    delay.taps = taps == 0 ? 1 : std::min(taps, DelayTaps);
    delay.tap_level = {};
    delay.tap_time = {};
    for (u32 tap = 0; tap < delay.taps; ++tap) {
        delay.tap_level[tap] = std::clamp(Read<float>(param, 0x20 + 8 * tap), -1.0f, 1.0f);
        delay.tap_time[tap] = std::clamp(Read<float>(param, 0x24 + 8 * tap), 0.0f, delay.max_time);
    }
    delay.skip_channels = Read<u32>(param, 0x80);
    const u32 flags = Read<u32>(param, 0x84);
    delay.low_pass = (flags & 1) != 0;
    // Without the flag for them the channels go into their lines as they are.
    for (u32 ch = 0; ch < MaxChannels; ++ch) {
        delay.input_gain[ch] = (flags & 2) != 0 ? Read<float>(param, 0x60 + 4 * ch) : 1.0f;
    }
    delay.set = true;
    delay.changed = true;
}

// size is the reverb size of the rack option: 1 holds 300 ms of early reflections, 0 holds 100.
std::unique_ptr<Reverb> MakeReverb(u32 sample_rate, u32 size) {
    auto reverb = std::make_unique<Reverb>();
    const float rate = static_cast<float>(sample_rate);
    reverb->early_line.assign(size == 1 ? 14400 : 4800, 0.0f);
    size_t loops = 0;
    for (const float time : CombTimes) {
        loops += static_cast<u32>(rate * time * 0.001f + 0.5f) | 1;
    }
    reverb->comb_line.assign(loops, 0.0f);
    size_t steps = 0;
    for (const float time : StageTimes) {
        steps += static_cast<u32>(rate * time * 0.001f + 0.5f);
    }
    for (auto& line : reverb->stage_lines) {
        line.assign(steps, 0.0f);
    }
    reverb->room_filter.skip_channels = 1u << LfeChannel;
    return reverb;
}

// The reverb of a reverb voice: its input through the reverb into system.out.
void RunReverb(System& system, Voice& voice) {
    Reverb& reverb = *voice.reverb;
    const u32 grain = system.grain;
    const u32 channels = voice.channels;
    const float rate = static_cast<float>(system.sample_rate);
    const float* in = voice.input.data();
    float* out = system.out.data();
    reverb.work.resize(static_cast<size_t>(6 + ReverbCombs) * grain);
    float* mono = reverb.work.data();
    float* direct = mono + grain;
    float* feed = direct + grain;
    float* old_direct = feed + grain;
    float* old_feed = old_direct + grain;
    float* smear = old_feed + grain;
    float* loops = smear + grain;

    // The reverb hears one channel: the sum of the input but for the low frequency effects.
    std::copy_n(in, grain, mono);
    const float share = channels == 8 ? 0.26699999f : channels == 6 ? 0.316000015f : 0.707000017f;
    if (channels == 8 || channels == 6 || channels == 2) {
        Ramp(in, mono, grain, share, share, false);
        for (u32 ch = 1; ch < channels; ++ch) {
            if (ch != LfeChannel) {
                Ramp(in + static_cast<size_t>(ch) * grain, mono, grain, share, share, true);
            }
        }
    }

    if (reverb.restart) {
        std::fill(reverb.early_line.begin(), reverb.early_line.end(), 0.0f);
        reverb.early_pos = 0;
        reverb.early_on = false;
        reverb.early_level = 1.0f;
        reverb.late_level = 1.0f;
        reverb.combs = {};
        std::fill(reverb.comb_line.begin(), reverb.comb_line.end(), 0.0f);
        reverb.stages = {};
        for (auto& line : reverb.stage_lines) {
            std::fill(line.begin(), line.end(), 0.0f);
        }
        reverb.room_filter.restart = true;
    }
    if (reverb.changed) {
        // The grain fades from the reflections as they were to the reflections as they are.
        RunEarly(reverb, old_direct, old_feed, mono, grain, false);
        ShapeEarly(reverb, rate);
        reverb.early_level = reverb.reflections * reverb.room;
        reverb.late_level = reverb.reverb * reverb.room;
        RunEarly(reverb, direct, feed, mono, grain, true);
        Ramp(direct, direct, grain, 0.0f, 1.0f, false);
        Ramp(feed, feed, grain, 0.0f, 1.0f, false);
        Ramp(old_direct, direct, grain, 1.0f, 0.0f, true);
        Ramp(old_feed, feed, grain, 1.0f, 0.0f, true);
        const bool clear = reverb.last_density != reverb.density;
        reverb.last_density = reverb.density;
        ShapeLate(reverb, rate, clear);
        // The low pass of the room: two equal steps of one pole, set by how much the room keeps
        // at the reference frequency.
        Filter& filter = reverb.room_filter;
        filter.type = 0;
        if (reverb.room_hf < 1.0f) {
            const float keep = reverb.room_hf;
            const float cosine = std::cos(reverb.hf_reference * 6.2831855f / rate);
            const float root =
                std::sqrt((keep + keep) * (1.0f - cosine) - keep * keep * (1.0f - cosine * cosine));
            const float pole = ((1.0f - keep * cosine) - root) / (1.0f - keep);
            filter.type = 0x20;
            filter.coefs = {(1.0f - pole) * (1.0f - pole), 0.0f, 0.0f, pole + pole, pole * -pole};
        }
    } else {
        RunEarly(reverb, direct, feed, mono, grain, true);
    }
    // The loops run four at a time when each is inside its own line. After a change of density or
    // a restart a loop can step into another line, so they run one after another.
    bool inside = true;
    for (const ReverbComb& comb : reverb.combs) {
        inside = inside && comb.pos < comb.length;
    }
    for (u32 i = 0; inside && i < ReverbCombs; i += 4) {
        RunCombs<4>(&reverb.combs[i], reverb.comb_line.data(), feed,
                    loops + static_cast<size_t>(i) * grain, grain);
    }
    for (u32 i = 0; !inside && i < ReverbCombs; ++i) {
        RunComb(reverb.combs[i], reverb.comb_line.data(), feed,
                loops + static_cast<size_t>(i) * grain, grain);
    }
    for (u32 ch = 0; ch < channels; ++ch) {
        float* plane = out + static_cast<size_t>(ch) * grain;
        if (ch == LfeChannel) {
            std::copy_n(in + static_cast<size_t>(ch) * grain, grain, plane);
            continue;
        }
        if (reverb.changed) {
            ShapeStages(reverb, ch, rate);
        }
        // Every second loop of the channel is quieter at a lower density.
        std::fill_n(smear, grain, 0.0f);
        u32 taken = 0;
        for (u32 i = 0; i < ReverbCombs; ++i) {
            if ((CombSets[ch] & (1u << i)) == 0) {
                continue;
            }
            const float gain = taken & 1
                                   ? 1.0f
                                   : 1.0f / (static_cast<float>(taken) * 0.5f * 20.0f + 40.0f) *
                                             (reverb.density - 100.0f) +
                                         1.0f;
            Ramp(loops + static_cast<size_t>(i) * grain, smear, grain, gain, gain, true);
            ++taken;
        }
        RunStages(reverb, ch, smear, grain);
        Ramp(direct, plane, grain, reverb.early_level, reverb.early_level, false);
        Ramp(smear, plane, grain, reverb.late_level, reverb.late_level, true);
    }
    RunFilter(reverb.room_filter, out, channels, grain);
    for (u32 ch = 0; ch < channels; ++ch) {
        float* plane = out + static_cast<size_t>(ch) * grain;
        const float wet = ch == LfeChannel ? 0.0f : reverb.wet;
        Ramp(plane, plane, grain, reverb.restart ? wet : reverb.last_wet[ch], wet, false);
        Ramp(in + static_cast<size_t>(ch) * grain, plane, grain,
             reverb.restart ? reverb.dry : reverb.last_dry[ch], reverb.dry, true);
        reverb.last_wet[ch] = wet;
        reverb.last_dry[ch] = reverb.dry;
    }
    reverb.changed = false;
    reverb.restart = false;
}

// The delay of a custom rack, or nullptr. After the rack option come the module count at 0x88 and
// 40 bytes a module from 0x90: the address of the module option, then the module id.
std::unique_ptr<Delay> MakeDelay(const void* option) {
    const u32 modules = std::min<u32>(Read<u32>(option, 0x88), 24);
    for (u32 i = 0; i < modules; ++i) {
        const size_t at = 0x90 + static_cast<size_t>(i) * 40;
        if (Read<u32>(option, at + 8) != ModuleDelay) {
            continue;
        }
        // The module option: size, kind, the most taps, the longest time in milliseconds. The
        // game only asks for the kind with a line per channel, the one made here.
        const void* module = Read<const void*>(option, at);
        auto delay = std::make_unique<Delay>();
        delay->max_taps = module ? Read<u32>(module, 8) : DelayTaps;
        delay->max_time = module ? Read<float>(module, 0xc) : 10000.0f;
        return delay;
    }
    return nullptr;
}

// The delay of a delay voice: its input through the delay into system.out.
void RunDelay(System& system, Voice& voice) {
    Delay& delay = *voice.delay;
    const u32 grain = system.grain;
    const size_t bytes = static_cast<size_t>(voice.channels) * grain * sizeof(float);
    if (!delay.set) {
        // The game set no delay yet: the input goes on as it is.
        std::memcpy(system.out.data(), voice.input.data(), bytes);
        return;
    }
    const float rate = static_cast<float>(system.sample_rate);
    if (delay.restart) {
        delay.restart = false;
        delay.length = static_cast<u32>(rate * delay.max_time * 0.001f + 0.5f);
        delay.lines.assign(static_cast<size_t>(delay.length) * MaxChannels, 0.0f);
        delay.pos = {};
        delay.low_state = {};
    }
    if (delay.changed) {
        delay.changed = false;
        ShapeDelay(delay, rate, grain);
    }
    delay.work.resize(grain);
    float* taps = delay.work.data();
    const u32 length = delay.length;
    const float dry = delay.level * delay.dry;
    const float wet = delay.level * delay.wet;
    for (u32 ch = 0; ch < voice.channels; ++ch) {
        const float* in = &voice.input[static_cast<size_t>(ch) * grain];
        float* out = &system.out[static_cast<size_t>(ch) * grain];
        // The low frequency effects and the channels the game names pass untouched.
        if (ch == LfeChannel || (delay.skip_channels >> ch & 1) != 0) {
            std::copy_n(in, grain, out);
            continue;
        }
        float* line = &delay.lines[static_cast<size_t>(ch) * length];
        u32& pos = delay.pos[ch];
        std::fill_n(taps, grain, 0.0f);
        for (u32 tap = 0; tap < delay.taps; ++tap) {
            u32 at = (pos + length - delay.tap_delay[tap]) % length;
            for (u32 i = 0; i < grain; ++i) {
                taps[i] += delay.tap_level[tap] * line[at];
                at = at + 1 == length ? 0 : at + 1;
            }
        }
        if (delay.low_pass) {
            float state = delay.low_state[ch];
            for (u32 i = 0; i < grain; ++i) {
                state = (1.0f - delay.pole) * taps[i] + delay.pole * state;
                taps[i] = state;
            }
            delay.low_state[ch] = state;
        }
        for (u32 i = 0; i < grain; ++i) {
            line[pos] = delay.input_gain[ch] * in[i] + delay.feed * taps[i];
            pos = pos + 1 == length ? 0 : pos + 1;
        }
        for (u32 i = 0; i < grain; ++i) {
            out[i] = dry * in[i] + wet * taps[i];
        }
    }
}

} // namespace Libraries::Ngs2::Mixer
