// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <cstring>
#include <limits>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_events.h>
#include <aaudio/AAudio.h>

#include "common/logging/log.h"

namespace Libraries::AudioOut {

// GR2port: mixes the ports' streams into one AAudio stream. Android's normal mixer, which some
// phones use for Bluetooth headphones, asks for up to 160 ms at once: more than SDL's own device
// keeps (three of its periods), so the sound stuttered.
class AndroidSound {
public:
    static constexpr int Rate = 48000;
    static constexpr int Channels = 2;
    static constexpr int FrameBytes = Channels * sizeof(float);
    // The frames AAudio keeps buffered: 512, or two bursts if longer, on the low-latency path, and
    // two 20 ms periods on the normal mixer.
    static constexpr int LowLatencyBufferFrames = 512;
    static constexpr int NormalBufferFrames = Rate / 25;
    // The sound a stream keeps for a game thread that runs late: two of its 256-frame periods.
    static constexpr int SpareFrames = 512;

    static AndroidSound& Get() {
        // Never destroyed: AAudio's and SDL's threads may still call in while the process exits.
        static AndroidSound& sound = *new AndroidSound;
        return sound;
    }

    void Add(SDL_AudioStream* stream) {
        std::scoped_lock lock{mutex};
        ports.push_back({.stream = stream});
        if (device == nullptr) {
            Open();
        }
    }

    void Remove(SDL_AudioStream* stream) {
        std::scoped_lock lock{mutex};
        std::erase_if(ports, [stream](const Port& port) { return port.stream == stream; });
    }

    // The most frames the stream asks for at once.
    int BufferFrames() {
        std::scoped_lock lock{mutex};
        return buffer_frames;
    }

private:
    struct Port {
        SDL_AudioStream* stream;
        // The least the stream held after a pull in this second.
        int least = std::numeric_limits<int>::max();
    };

    AndroidSound() {
        SDL_AddEventWatch(&AndroidSound::Lifecycle, this);
    }

    // As SDL's own device did, the sound stops while the app is in the background.
    static bool Lifecycle(void* user, SDL_Event* event) {
        if (event->type != SDL_EVENT_DID_ENTER_BACKGROUND &&
            event->type != SDL_EVENT_DID_ENTER_FOREGROUND) {
            return true;
        }
        auto& sound = *static_cast<AndroidSound*>(user);
        std::scoped_lock lock{sound.mutex};
        sound.background = event->type == SDL_EVENT_DID_ENTER_BACKGROUND;
        if (sound.device != nullptr) {
            if (sound.background) {
                AAudioStream_requestPause(sound.device);
            } else {
                AAudioStream_requestStart(sound.device);
            }
        }
        return true;
    }

    void Open() {
        AAudioStreamBuilder* builder = nullptr;
        if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) {
            LOG_ERROR(Lib_AudioOut, "AAudio: no stream builder");
            return;
        }
        AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
        AAudioStreamBuilder_setChannelCount(builder, Channels);
        AAudioStreamBuilder_setSampleRate(builder, Rate);
        AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setDataCallback(builder, &AndroidSound::Data, this);
        AAudioStreamBuilder_setErrorCallback(builder, &AndroidSound::Error, this);
        const aaudio_result_t opened = AAudioStreamBuilder_openStream(builder, &device);
        AAudioStreamBuilder_delete(builder);
        if (opened != AAUDIO_OK) {
            LOG_ERROR(Lib_AudioOut, "AAudio: the stream did not open: {}",
                      AAudio_convertResultToText(opened));
            device = nullptr;
            return;
        }
        const bool low_latency =
            AAudioStream_getPerformanceMode(device) == AAUDIO_PERFORMANCE_MODE_LOW_LATENCY;
        const int burst = AAudioStream_getFramesPerBurst(device);
        AAudioStream_setBufferSizeInFrames(
            device, low_latency ? std::max(LowLatencyBufferFrames, 2 * burst) : NormalBufferFrames);
        buffer_frames = std::max(AAudioStream_getBufferSizeInFrames(device), burst);
        mix.resize(static_cast<size_t>(AAudioStream_getBufferCapacityInFrames(device)) * Channels);
        window = 0;
        LOG_INFO(Lib_AudioOut, "AAudio: {} path, {} frames a burst, {} of {} frames buffered",
                 low_latency ? "low latency" : "normal mixer", burst,
                 AAudioStream_getBufferSizeInFrames(device),
                 AAudioStream_getBufferCapacityInFrames(device));
        if (!background) {
            AAudioStream_requestStart(device);
        }
    }

    // Takes up to frames from the stream, adding them to out when it is set; returns the frames.
    int Take(SDL_AudioStream* stream, float* out, int frames) {
        int done = 0;
        while (done < frames) {
            const int wanted = std::min<int>(frames - done, mix.size() / Channels);
            const int got = SDL_GetAudioStreamData(stream, mix.data(), wanted * FrameBytes);
            if (got <= 0) {
                break;
            }
            const int samples = got / sizeof(float);
            if (out != nullptr) {
                for (int i = 0; i < samples; i++) {
                    out[done * Channels + i] += mix[i];
                }
            }
            done += samples / Channels;
            if (samples < wanted * Channels) {
                break;
            }
        }
        return done;
    }

    static aaudio_data_callback_result_t Data(AAudioStream*, void* user, void* data,
                                              int32_t frames) {
        auto& sound = *static_cast<AndroidSound*>(user);
        float* out = static_cast<float*>(data);
        std::memset(out, 0, static_cast<size_t>(frames) * FrameBytes);
        std::scoped_lock lock{sound.mutex};
        for (Port& port : sound.ports) {
            sound.Take(port.stream, out, frames);
            port.least =
                std::min(port.least, SDL_GetAudioStreamAvailable(port.stream) / FrameBytes);
        }
        // Once a second, drops what a stream held past the spare after every pull. It would stay as
        // delay, and a sound the game plays on two ports would be heard twice.
        sound.window += frames;
        if (sound.window >= Rate) {
            sound.window = 0;
            for (Port& port : sound.ports) {
                if (port.least != std::numeric_limits<int>::max() && port.least > SpareFrames) {
                    sound.Take(port.stream, nullptr, port.least - SpareFrames);
                }
                port.least = std::numeric_limits<int>::max();
            }
        }
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    // A stream whose device went away, as when headphones connect, opens again on the new one.
    static void Error(AAudioStream*, void* user, aaudio_result_t error) {
        auto& sound = *static_cast<AndroidSound*>(user);
        LOG_INFO(Lib_AudioOut, "AAudio: the stream stopped: {}", AAudio_convertResultToText(error));
        // The stream cannot be closed from its own callback, nor while its data callback waits for
        // the lock.
        std::thread([&sound] {
            AAudioStream* stopped = nullptr;
            {
                std::scoped_lock lock{sound.mutex};
                stopped = std::exchange(sound.device, nullptr);
            }
            if (stopped != nullptr) {
                AAudioStream_close(stopped);
            }
            std::scoped_lock lock{sound.mutex};
            if (sound.device == nullptr) {
                sound.Open();
            }
        }).detach();
    }

    std::mutex mutex;
    std::vector<Port> ports;
    AAudioStream* device = nullptr;
    bool background = false;
    int buffer_frames = 0;
    // The frames the device took since the streams' spare was last dropped.
    int window = 0;
    std::vector<float> mix;
};

} // namespace Libraries::AudioOut
