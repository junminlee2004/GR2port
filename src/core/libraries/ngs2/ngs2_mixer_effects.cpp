// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include "core/libraries/ngs2/ngs2_mixer_state.h"

namespace Libraries::Ngs2::Mixer {

namespace {

// The coefficients of a filter from its type, frequency, Q and level.
void ShapeFilter(Filter& filter, u32 sample_rate) {
    const u32 type = filter.type;
    if (type == 0x20) {
        filter.coefs = filter.values;
        return;
    }
    if (type < 1 || type > 10) {
        filter.coefs = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        return;
    }
    const float turn = filter.values[0] / static_cast<float>(sample_rate);
    const float w = turn < 0.001f ? 0.00628318591f : std::min(turn, 0.499f) * 6.28318548f;
    const float q = filter.values[1] < 1e-4f ? 1e-4f : std::min(filter.values[1], 32.0f);
    const float sine = std::sin(w);
    const float cosine = std::cos(w);
    // b: what the output takes of the inputs. a: what it gives back of the outputs, a[0] the
    // scale of the lot.
    std::array<float, 3> b{};
    std::array<float, 3> a{};
    if (type <= 5) {
        const float alpha = sine / (q + q);
        a = {1.0f + alpha, -2.0f * cosine, 1.0f - alpha};
        switch (type) {
        case 1: // Low pass.
            b = {(1.0f - cosine) * 0.5f, 1.0f - cosine, (1.0f - cosine) * 0.5f};
            break;
        case 2: // High pass.
            b = {(1.0f + cosine) * 0.5f, -(1.0f + cosine), (1.0f + cosine) * 0.5f};
            break;
        case 3: // Band pass, the skirts at the level of the input.
            b = {sine * 0.5f, 0.0f, -sine * 0.5f};
            break;
        case 4: // Band pass, the peak at the level of the input.
            b = {alpha, 0.0f, -alpha};
            break;
        default: // Notch.
            b = {1.0f, -2.0f * cosine, 1.0f};
            break;
        }
    } else if (type <= 8) {
        // The level is the gain of the shelf or the peak.
        const float gain = std::sqrt(std::max(filter.values[2], 1e-4f));
        if (type == 8) {
            const float alpha = sine / (q + q);
            b = {1.0f + alpha * gain, -2.0f * cosine, 1.0f - alpha * gain};
            a = {1.0f + alpha / gain, -2.0f * cosine, 1.0f - alpha / gain};
        } else {
            const float slope = std::sqrt(gain) / q * sine;
            const float more = gain + 1.0f;
            const float less = gain - 1.0f;
            if (type == 6) { // Low shelf.
                b = {gain * (more - less * cosine + slope), 2.0f * gain * (less - more * cosine),
                     gain * (more - less * cosine - slope)};
                a = {more + less * cosine + slope, -2.0f * (less + more * cosine),
                     more + less * cosine - slope};
            } else { // High shelf.
                b = {gain * (more + less * cosine + slope), -2.0f * gain * (less + more * cosine),
                     gain * (more + less * cosine - slope)};
                a = {more - less * cosine + slope, 2.0f * (less - more * cosine),
                     more - less * cosine - slope};
            }
        }
    } else if (type == 9) { // Low pass of one pole.
        b = {sine, sine, 0.0f};
        a = {sine + cosine + 1.0f, sine - cosine - 1.0f, 0.0f};
    } else { // High pass of one pole.
        b = {cosine + 1.0f, -(cosine + 1.0f), 0.0f};
        a = {sine + cosine + 1.0f, sine - cosine - 1.0f, 0.0f};
    }
    const float scale = 1.0f / a[0];
    filter.coefs = {b[0] * scale, b[1] * scale, b[2] * scale, -a[1] * scale, -a[2] * scale};
}

// Runs a filter over N channels of the grain in planes, side by side. The input part of the
// outputs waits for nothing and goes first over a stretch; the two steps that wait for the last
// two outputs follow, two samples at a time.
template <u32 N>
void RunFilterChannels(Filter& filter, float* planes, const u32* channels, u32 grain) {
    // A copy the stores cannot change, so it stays in registers.
    const std::array<float, 5> c = filter.coefs;
    constexpr u32 Stretch = 64;
    std::array<std::array<float, Stretch>, N> fed;
    std::array<float*, N> samples;
    std::array<float, N> x1;
    std::array<float, N> x2;
    std::array<float, N> y1;
    std::array<float, N> y2;
    for (u32 k = 0; k < N; ++k) {
        samples[k] = planes + static_cast<size_t>(channels[k]) * grain;
        const auto& history = filter.history[channels[k]];
        x1[k] = history[0];
        x2[k] = history[1];
        y1[k] = history[2];
        y2[k] = history[3];
    }
    for (u32 at = 0; at < grain; at += Stretch) {
        const u32 count = std::min(Stretch, grain - at);
        for (u32 k = 0; k < N; ++k) {
            const float* x = samples[k] + at;
            float* part = fed[k].data();
            part[0] = c[0] * x[0] + c[1] * x1[k] + c[2] * x2[k];
            if (count > 1) {
                part[1] = c[0] * x[1] + c[1] * x[0] + c[2] * x1[k];
            }
            for (u32 i = 2; i < count; ++i) {
                part[i] = c[0] * x[i] + c[1] * x[i - 1] + c[2] * x[i - 2];
            }
            x2[k] = count > 1 ? x[count - 2] : x1[k];
            x1[k] = x[count - 1];
        }
        u32 i = 0;
        for (; i + 2 <= count; i += 2) {
            for (u32 k = 0; k < N; ++k) {
                const float first = fed[k][i] + c[3] * y1[k] + c[4] * y2[k];
                const float second = fed[k][i + 1] + c[3] * first + c[4] * y1[k];
                samples[k][at + i] = first;
                samples[k][at + i + 1] = second;
                y2[k] = first;
                y1[k] = second;
            }
        }
        for (; i < count; ++i) {
            for (u32 k = 0; k < N; ++k) {
                const float y = fed[k][i] + c[3] * y1[k] + c[4] * y2[k];
                samples[k][at + i] = y;
                y2[k] = y1[k];
                y1[k] = y;
            }
        }
    }
    for (u32 k = 0; k < N; ++k) {
        filter.history[channels[k]] = {x1[k], x2[k], y1[k], y2[k]};
    }
}

// Steps the gains of N channels from first on towards their aims over count samples of a
// stretch, side by side.
template <u32 N>
void StepGains(Compressor& compressor, float* stretch, u32 first, const float* aims,
               const float* lefts, u32 count, u32 grain) {
    // A copy the stores cannot change, so it stays in a register.
    const float after = compressor.level;
    std::array<float*, N> samples;
    std::array<float, N> gains;
    for (u32 k = 0; k < N; ++k) {
        samples[k] = stretch + static_cast<size_t>(first + k) * grain;
        gains[k] = compressor.gain[first + k];
    }
    for (u32 i = 0; i < count; ++i) {
        for (u32 k = 0; k < N; ++k) {
            gains[k] = aims[k] + lefts[k] * (gains[k] - aims[k]);
            samples[k][i] *= after * gains[k];
        }
    }
    for (u32 k = 0; k < N; ++k) {
        const float aim = aims[k];
        const float left = lefts[k];
        float gain = gains[k];
        // A gain that steps no further has arrived.
        if (std::abs(aim - gain) < 0.01f && gain == aim + left * (gain - aim)) {
            gain = aim;
        }
        compressor.gain[first + k] = gain;
    }
}

// The shapes an envelope point takes from the height before it to its own, as the part of the
// way done at each of 256 steps: 1 exponential, 2 logarithmic, 3 an S, 4 an S turned over, 5 a
// quarter of a sine going up, 6 the same going down. Curve 0 is a line and has no table.
constexpr u32 CurveSteps = 256;
using CurveTable = std::array<float, CurveSteps + 2>;

const std::array<CurveTable, 7>& EnvelopeCurves() {
    static const auto curves = [] {
        std::array<CurveTable, 7> tables{};
        const double pi = 3.14159265358979323846;
        for (u32 i = 0; i <= CurveSteps; ++i) {
            const double x = static_cast<double>(i) / CurveSteps;
            tables[1][i] = static_cast<float>((std::pow(10.0, x) - 1.0) / 9.0);
            tables[2][i] = static_cast<float>(std::log10(1.0 + 9.0 * x));
            tables[3][i] = static_cast<float>((1.0 - std::cos(pi * x)) / 2.0);
            tables[4][i] = static_cast<float>(std::acos(1.0 - 2.0 * x) / pi);
            tables[5][i] = static_cast<float>(std::sin(pi * x / 2.0));
            tables[6][i] = static_cast<float>(1.0 - std::cos(pi * x / 2.0));
        }
        return tables;
    }();
    return curves;
}

} // namespace

void ResetEnvelope(Envelope& envelope) {
    envelope.point = 0;
    envelope.done = 0;
    envelope.from = 0.0f;
    envelope.releasing = false;
    // Without points the voice plays at full height.
    envelope.height = envelope.forward == 0 ? 1.0f : 0.0f;
}

void SetEnvelope(Envelope& envelope, const void* param) {
    const u32 forward = Read<u32>(param, 8);
    const u32 release = Read<u32>(param, 0xc);
    const auto* points = Read<const OrbisNgs2EnvelopePoint*>(param, 0x10);
    if (!points || forward + release > MaxEnvelopePoints) {
        envelope.forward = 0;
        envelope.release = 0;
    } else {
        envelope.forward = forward;
        envelope.release = release;
        std::copy_n(points, forward + release, envelope.points.begin());
        for (u32 i = 0; i < forward + release; ++i) {
            envelope.points[i].height = std::clamp(envelope.points[i].height, 0.0f, 1.0f);
        }
    }
    envelope.set = true;
    ResetEnvelope(envelope);
}

void SetFilter(Voice& voice, const void* param) {
    const u32 index = Read<u32>(param, 8);
    if (index >= MaxFilters) {
        return;
    }
    Filter& filter = voice.filters[index];
    filter.location = Read<u32>(param, 0xc);
    filter.type = Read<u32>(param, 0x10);
    filter.skip_channels = Read<u32>(param, 0x14);
    filter.values = Read<std::array<float, 5>>(param, 0x18);
    filter.set = true;
    filter.changed = true;
}

// Runs a filter over the channels of the grain in planes.
void RunFilter(Filter& filter, float* planes, u32 channels, u32 grain) {
    const bool restart = filter.restart;
    filter.restart = false;
    // The channels it runs on, eight at a time.
    std::array<u32, MaxChannels> running;
    u32 count = 0;
    for (u32 ch = 0; ch < channels; ++ch) {
        auto& history = filter.history[ch];
        if (filter.skip_channels & (1u << ch)) {
            history = {};
            continue;
        }
        if (restart) {
            history = {};
        }
        float* samples = planes + static_cast<size_t>(ch) * grain;
        if (filter.type == 0) {
            // Off, yet in step with the signal for the day it is turned on.
            const float last = samples[grain - 1];
            const float before = grain > 1 ? samples[grain - 2] : history[0];
            history = {last, before, last, before};
            continue;
        }
        running[count++] = ch;
    }
    u32 at = 0;
    for (; at + 8 <= count; at += 8) {
        RunFilterChannels<8>(filter, planes, &running[at], grain);
    }
    if (at + 4 <= count) {
        RunFilterChannels<4>(filter, planes, &running[at], grain);
        at += 4;
    }
    if (at + 2 <= count) {
        RunFilterChannels<2>(filter, planes, &running[at], grain);
        at += 2;
    }
    if (at < count) {
        RunFilterChannels<1>(filter, planes, &running[at], grain);
    }
}

// Runs the filters of the voice that sit at this location over the grain in planes.
void RunFilters(System& system, Voice& voice, u32 location, float* planes) {
    for (Filter& filter : voice.filters) {
        if (!filter.set) {
            continue;
        }
        if (filter.changed) {
            ShapeFilter(filter, system.sample_rate);
            filter.changed = false;
        }
        if (filter.location != location) {
            continue;
        }
        RunFilter(filter, planes, voice.channels, system.grain);
    }
}

// Runs the compressor of the voice over the channels of the grain in system.out.
void RunCompressor(System& system, Voice& voice, u32 channels) {
    Compressor& compressor = voice.compressor;
    if (!compressor.set) {
        return;
    }
    if (compressor.restart) {
        compressor.gain.fill(1.0f);
        compressor.restart = false;
    }
    if (compressor.changed) {
        const auto left_after_sample = [&](float seconds) {
            const u32 samples = static_cast<u32>(static_cast<float>(system.sample_rate) * seconds);
            return samples != 0 ? std::exp(-1.0f / static_cast<float>(samples)) : 0.0f;
        };
        compressor.attack = left_after_sample(compressor.attack_time);
        compressor.release = left_after_sample(compressor.release_time);
        compressor.changed = false;
    }
    if (compressor.flags & 1) {
        compressor.gain.fill(1.0f);
        return;
    }
    const u32 grain = system.grain;
    const float threshold = compressor.threshold;
    const float knee_start = threshold * (1.0f - compressor.knee * 0.5f);
    // The level is taken, and the gain aimed, a stretch of 32 samples at a time.
    for (u32 at = 0; at < grain; at += 32) {
        const u32 count = std::min<u32>(32, grain - at);
        std::array<float, MaxChannels> levels{};
        for (u32 ch = 0; ch < channels; ++ch) {
            const float* samples = &system.out[static_cast<size_t>(ch) * grain + at];
            float level = 0.0f;
            if (compressor.flags & 2) {
                for (u32 i = 0; i < count; ++i) {
                    level += samples[i] * samples[i];
                }
                level = std::sqrt(level / static_cast<float>(count));
            } else {
                // Four peaks side by side. A sample that is not a number passes every peak by.
                std::array<float, 4> peaks{};
                u32 i = 0;
                for (; i + 4 <= count; i += 4) {
                    for (u32 k = 0; k < 4; ++k) {
                        peaks[k] = std::max(peaks[k], std::abs(samples[i + k]));
                    }
                }
                for (; i < count; ++i) {
                    peaks[0] = std::max(peaks[0], std::abs(samples[i]));
                }
                level = std::max(std::max(peaks[0], peaks[1]), std::max(peaks[2], peaks[3]));
            }
            levels[ch] = level;
        }
        // The channels move as one, by the loudest of them.
        const bool apart = (compressor.flags & 8) != 0;
        float loudest = 0.0f;
        for (u32 ch = 0; ch < channels; ++ch) {
            if (!apart || ch != LfeChannel) {
                loudest = std::max(loudest, levels[ch]);
            }
        }
        for (u32 ch = 0; ch < channels; ++ch) {
            if (!apart || ch != LfeChannel) {
                levels[ch] = loudest;
            }
        }
        std::array<float, MaxChannels> aims;
        std::array<float, MaxChannels> lefts;
        for (u32 ch = 0; ch < channels; ++ch) {
            const float level = levels[ch];
            float aim = 1.0f;
            const float into_knee = level - knee_start;
            if (compressor.knee > 0.0f && into_knee > 0.0f && into_knee < threshold - knee_start) {
                const float part = into_knee / (threshold - knee_start);
                aim = (knee_start + into_knee * (part * 0.5f * (compressor.ratio - 1.0f) + 1.0f)) /
                      level;
            } else if (threshold < level) {
                aim = (threshold + (level - threshold) * compressor.ratio) / level;
            }
            aims[ch] = aim;
            lefts[ch] = compressor.gain[ch] <= aim ? compressor.release : compressor.attack;
        }
        float* stretch = &system.out[at];
        u32 ch = 0;
        for (; ch + 4 <= channels; ch += 4) {
            StepGains<4>(compressor, stretch, ch, &aims[ch], &lefts[ch], count, grain);
        }
        if (ch + 2 <= channels) {
            StepGains<2>(compressor, stretch, ch, &aims[ch], &lefts[ch], count, grain);
            ch += 2;
        }
        if (ch < channels) {
            StepGains<1>(compressor, stretch, ch, &aims[ch], &lefts[ch], count, grain);
        }
    }
}

// The envelope gain of each sample of the grain into system.gain. Returns false once the
// envelope has ended the voice: a release that ran out, or forward points that end at zero.
bool RunEnvelope(System& system, Voice& voice) {
    Envelope& envelope = voice.envelope;
    float* gain = system.gain.data();
    const u32 grain = system.grain;
    if ((voice.flags & StateStopped) && !envelope.releasing) {
        envelope.releasing = true;
        envelope.point = envelope.forward;
        envelope.done = 0;
        envelope.from = envelope.height;
    }
    const u32 end = envelope.releasing ? envelope.forward + envelope.release : envelope.forward;
    float height = envelope.height;
    bool alive = true;
    u32 at = 0;
    while (at < grain) {
        if (envelope.point >= end) {
            alive = !envelope.releasing && height != 0.0f;
            if (envelope.releasing) {
                height = 0.0f;
            }
            std::fill(gain + at, gain + grain, height);
            break;
        }
        const OrbisNgs2EnvelopePoint& point = envelope.points[envelope.point];
        const u32 count = envelope.done < point.duration
                              ? std::min(grain - at, point.duration - envelope.done)
                              : 0;
        const float rise = point.height - envelope.from;
        float next = height;
        if (point.curve == 0) {
            const float slope = rise / static_cast<float>(point.duration);
            for (u32 i = 0; i < count; ++i) {
                gain[at + i] = height + slope * static_cast<float>(i);
            }
            next = height + slope * static_cast<float>(count);
        } else if (rise != 0.0f) {
            const u32 shape = point.curve == 5 && rise < 0.0f ? 6 : std::min<u32>(point.curve, 5);
            const CurveTable& table = EnvelopeCurves()[shape];
            const float step = static_cast<float>(CurveSteps) / static_cast<float>(point.duration);
            float x = step * static_cast<float>(envelope.done);
            for (u32 i = 0; i < count; ++i) {
                const u32 index = static_cast<u32>(x);
                const float part = x - static_cast<float>(index);
                next = envelope.from +
                       rise * (table[index] + (table[index + 1] - table[index]) * part);
                gain[at + i] = next;
                x += step;
            }
        } else {
            std::fill_n(gain + at, count, height);
        }
        envelope.done += count;
        height = next;
        if (envelope.done >= point.duration) {
            height = point.height;
            envelope.from = height;
            envelope.done = 0;
            ++envelope.point;
        }
        at += count;
    }
    envelope.height = height;
    return alive;
}

} // namespace Libraries::Ngs2::Mixer
