// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>
#include <xbyak/xbyak.h>

#include "common/logging/log.h"
#include "core/recompiled/recompiled.h"
#include "graphics/gr2port/cloth_step.h"
#include "graphics/gr2port/hooks.h"

namespace Gr2Port::ClothStep {

namespace {

using StepFunction = void PS4_SYSV_ABI (*)(u8* object);
// Writes the object's animated places to places, in the world if world is 1.
using PoseFunction = void PS4_SYSV_ABI (*)(u8* object, float* places, u8 world, u8 other_bones);

// The game step's time in seconds, a float.
constexpr VAddr StepTime = 0x1efb104;
// The frames per second the steps are made for.
constexpr float GameRate = 30.0f;

// The steps of the game's two kinds of cloth: FUN_014f2280(cloth) and FUN_015040c0(scarf).
constexpr Hooks::Entry ClothEntry{0x14f2280, 6, Hooks::FramePrologue};
constexpr Hooks::Entry ScarfEntry{0x15040c0, 6, Hooks::FramePrologue};
constexpr VAddr ClothPose = 0x14f2160;
constexpr VAddr ScarfPose = 0x1503e30;

// Fields of both kinds. A cloth has Rows x Columns nodes and a scarf has two in each row.
constexpr u32 Root = 0x20;
constexpr u32 Rows = 0x40;
constexpr u32 ClothColumns = 0x44;
constexpr u32 ClothPlaces = 0x80;
constexpr u32 ClothSpeeds = 0x88;
constexpr u32 ScarfPlaces = 0xb8;
constexpr u32 ScarfSpeeds = 0xc0;
// A cloth points to the waves of its columns, and a scarf holds its three.
constexpr u32 ClothWaves = 0x128;
constexpr u32 ScarfWaves = 0x58;
constexpr s32 ScarfWaveCount = 3;

// Waves: their count, their table and a table entry's phase in cycles.
constexpr u32 WavesBytes = 0x18;
constexpr u32 WavesTable = 0x10;
constexpr u32 WaveBytes = 0x1c;
constexpr u32 WavePhase = 4;

// The root of a character's cloth: the count of its updates, its gravity for a 30 fps frame, the
// step's gravity and air, its axes and, while it is above 0, the steps that only put the cloth at
// its animated place.
constexpr u32 RootBytes = 0x150;
constexpr u32 RootUpdates = 0x2c;
constexpr u32 RootFrameGravity = 0x50;
constexpr u32 RootGravity = 0x80;
constexpr u32 RootAir = 0x90;
constexpr u32 RootAxes = 0xf0;
constexpr u32 RootPause = 0x138;

// The game passes this distance squared for a cloth that has come apart.
constexpr float LostDistance = 1e5f;
// How long a cloth that no longer steps keeps its record.
constexpr std::chrono::seconds RecordLife{5};

struct alignas(16) Vector {
    float x;
    float y;
    float z;
    float w;
};

VAddr g_module_base = 0;
StepFunction g_cloth_step = nullptr;
StepFunction g_scarf_step = nullptr;

template <typename T>
T Field(const u8* object, u32 offset) {
    T value;
    std::memcpy(&value, object + offset, sizeof(value));
    return value;
}

template <typename T>
void SetField(u8* object, u32 offset, T value) {
    std::memcpy(object + offset, &value, sizeof(value));
}

Vector operator+(const Vector& a, const Vector& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z, 0.0f};
}

Vector operator-(const Vector& a, const Vector& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z, 0.0f};
}

Vector operator*(const Vector& a, float scale) {
    return {a.x * scale, a.y * scale, a.z * scale, 0.0f};
}

float Dot(const Vector& a, const Vector& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vector Mix(const Vector& a, const Vector& b, float share) {
    return a + (b - a) * share;
}

// The wearer's axes, at length 1.
using Axes = std::array<Vector, 3>;

Vector ToWearer(const Axes& axes, const Vector& v) {
    return {Dot(axes[0], v), Dot(axes[1], v), Dot(axes[2], v), 0.0f};
}

Vector ToWorld(const Axes& axes, const Vector& v) {
    return axes[0] * v.x + axes[1] * v.y + axes[2] * v.z;
}

// One kind of cloth, and an object of it.
struct Cloth {
    u8* object;
    StepFunction step;
    VAddr pose;
    size_t nodes;
    Vector* places;
    Vector* speeds;
    u8* waves;
    s32 wave_lists;
};

// What a cloth was at one of its steps. Times count 30 fps frames.
struct Moment {
    double time;
    Axes axes;
    std::vector<Vector> animated;
    // From the animated places, along the wearer's axes.
    std::vector<Vector> offsets;
    // What the game's step for a whole frame would add to the offsets. Empty before a step.
    std::vector<Vector> changes;
};

class Record {
public:
    std::chrono::steady_clock::time_point used{};
    s32 updates = -1;

    /// Whether the cloth is where the last step left it, so nothing else moved it since.
    bool Continues(const Cloth& cloth) const {
        return written.size() == cloth.nodes &&
               std::memcmp(written.data(), cloth.places, cloth.nodes * sizeof(Vector)) == 0;
    }

    void Forget() {
        written.clear();
    }

    /// Takes the cloth's places and its speeds, which are moves in a whole 30 fps frame, as its
    /// state at the step before this one. Its wearer moved by the nodes' mean speed.
    void Restart(const Cloth& cloth, const std::vector<Vector>& animated, const Axes& axes,
                 float frames) {
        Vector drift{};
        for (size_t i = 0; i < cloth.nodes; i++) {
            drift = drift + cloth.speeds[i];
        }
        drift = drift * (1.0f / static_cast<float>(cloth.nodes));
        count = 0;
        for (const double age : {2.0, 0.0}) {
            Moment& moment = Add(time - age);
            const float back = frames + static_cast<float>(age);
            moment.axes = axes;
            for (size_t i = 0; i < cloth.nodes; i++) {
                moment.animated.push_back(animated[i] - drift * back);
                moment.offsets.push_back(
                    ToWearer(axes, cloth.places[i] - (animated[i] - drift * frames)));
            }
        }
    }

    /// Moves the cloth by one step of frames 30 fps frames.
    void Step(const Cloth& cloth, const std::vector<Vector>& animated, const Axes& axes,
              float frames, const auto& whole_step) {
        const std::vector<Vector> offsets = moments[Index(count - 1)].offsets;
        At(time - 1.0, &Moment::offsets, offsets_before);
        Moment& moment = Add(time + frames);
        moment.axes = axes;
        moment.animated = animated;
        const double last = time;
        time += frames;
        // The state a whole 30 fps frame ago: the wearer as it was then, with the cloth's offsets
        // of the last step and their change in the frame up to it.
        At(time - 1.0, &Moment::animated, animated_before);
        At(time - 2.0, &Moment::animated, animated_earlier);
        const Axes axes_before = AxesAt(time - 1.0);
        const Axes axes_earlier = AxesAt(time - 2.0);
        for (size_t i = 0; i < cloth.nodes; i++) {
            const Vector place = animated_before[i] + ToWorld(axes_before, offsets[i]);
            const Vector earlier = animated_earlier[i] + ToWorld(axes_earlier, offsets_before[i]);
            cloth.places[i] = {place.x, place.y, place.z, 1.0f};
            cloth.speeds[i] = place - earlier;
        }
        whole_step();
        for (size_t i = 0; i < cloth.nodes; i++) {
            moment.changes.push_back(ToWearer(axes, cloth.places[i] - animated[i]) - offsets[i]);
        }
        // The change in this step, from the middle of the frame that the change spans.
        At(last + 1.5 * frames - 0.5, &Moment::changes, changes);
        bool lost = false;
        for (size_t i = 0; i < cloth.nodes; i++) {
            const Vector offset = offsets[i] + changes[i] * frames;
            lost |= !(Dot(offset, offset) < LostDistance * LostDistance);
            moment.offsets.push_back(offset);
            const Vector place = animated[i] + ToWorld(axes, offset);
            cloth.places[i] = {place.x, place.y, place.z, 1.0f};
        }
        if (lost) {
            for (size_t i = 0; i < cloth.nodes; i++) {
                cloth.places[i] = {animated[i].x, animated[i].y, animated[i].z, 1.0f};
                cloth.speeds[i] = {};
            }
            Forget();
            return;
        }
        written.assign(cloth.places, cloth.places + cloth.nodes);
    }

private:
    size_t Index(size_t age_order) const {
        return (oldest + age_order) % moments.size();
    }

    /// A new last moment. Moments older than the steps look back to are used again.
    Moment& Add(double at) {
        while (count > 2 && moments[Index(1)].time < at - Reach) {
            oldest = Index(1);
            count--;
        }
        if (count == moments.size()) {
            std::rotate(moments.begin(), moments.begin() + static_cast<s64>(oldest), moments.end());
            oldest = 0;
            moments.emplace_back();
        }
        Moment& moment = moments[Index(count++)];
        moment.time = at;
        moment.animated.clear();
        moment.offsets.clear();
        moment.changes.clear();
        return moment;
    }

    /// The moments around a time and the share of the way from the first to the second, among
    /// those that hold field.
    struct Span {
        const Moment* from;
        const Moment* to;
        float share;
    };
    Span Around(double at, std::vector<Vector> Moment::* field) const {
        const Moment* after = nullptr;
        for (size_t i = count; i-- > 0;) {
            const Moment& moment = moments[Index(i)];
            if ((moment.*field).empty()) {
                continue;
            }
            if (moment.time <= at) {
                if (after == nullptr) {
                    return {&moment, &moment, 0.0f};
                }
                return {&moment, after,
                        static_cast<float>((at - moment.time) / (after->time - moment.time))};
            }
            after = &moment;
        }
        return {after, after, 0.0f};
    }

    void At(double at, std::vector<Vector> Moment::* field, std::vector<Vector>& out) const {
        const Span span = Around(at, field);
        const std::vector<Vector>& from = span.from->*field;
        const std::vector<Vector>& to = span.to->*field;
        out.resize(from.size());
        for (size_t i = 0; i < from.size(); i++) {
            out[i] = Mix(from[i], to[i], span.share);
        }
    }

    Axes AxesAt(double at) const {
        const Span span = Around(at, &Moment::animated);
        Axes axes;
        for (size_t i = 0; i < axes.size(); i++) {
            axes[i] = Mix(span.from->axes[i], span.to->axes[i], span.share);
        }
        return axes;
    }

    // How far back a step looks, in 30 fps frames.
    static constexpr double Reach = 2.0;

    double time = 0.0;
    // A ring of the last moments.
    std::vector<Moment> moments;
    size_t oldest = 0;
    size_t count = 0;
    // The places the last step left.
    std::vector<Vector> written;
    std::vector<Vector> offsets_before;
    std::vector<Vector> animated_before;
    std::vector<Vector> animated_earlier;
    std::vector<Vector> changes;
};

std::mutex g_records_mutex;
std::unordered_map<const u8*, std::unique_ptr<Record>> g_records;

// The object's record. The game's workers step different objects at the same time, each object in
// one of them, and a record in use is never old enough to go.
Record& RecordOf(const u8* object) {
    const auto now = std::chrono::steady_clock::now();
    const std::scoped_lock lock{g_records_mutex};
    auto found = g_records.find(object);
    if (found == g_records.end()) {
        std::erase_if(g_records,
                      [&](const auto& entry) { return now - entry.second->used > RecordLife; });
        found = g_records.emplace(object, std::make_unique<Record>()).first;
    }
    found->second->used = now;
    return *found->second;
}

// A step turns each wave by its turn in a 30 fps frame. Leaves the wave with share of that turn.
class WaveTurns {
public:
    WaveTurns(const Cloth& cloth, float share_) : share{share_} {
        for (s32 i = 0; cloth.waves != nullptr && i < cloth.wave_lists; i++) {
            const u8* const waves = cloth.waves + i * WavesBytes;
            u8* const table = Field<u8*>(waves, WavesTable);
            for (s32 k = 0; table != nullptr && k < Field<s32>(waves, 0); k++) {
                u8* const wave = table + k * WaveBytes;
                turns.emplace_back(wave, Field<float>(wave, WavePhase));
            }
        }
    }
    ~WaveTurns() {
        for (const auto& [wave, before] : turns) {
            const float turn = Field<float>(wave, WavePhase) - before;
            const float phase = before + (turn - std::floor(turn)) * share;
            SetField(wave, WavePhase, phase - std::floor(phase));
        }
    }

private:
    float share;
    std::vector<std::pair<u8*, float>> turns;
};

void Run(const Cloth& cloth, bool frame_gravity) {
    const float frames = Field<float>(Hooks::Code(g_module_base, StepTime), 0) * GameRate;
    const u8* const root = Field<const u8*>(cloth.object, Root);
    // The step reads the root only. This copy holds the amounts for a whole 30 fps frame.
    alignas(32) std::array<u8, RootBytes> frame_root;
    std::memcpy(frame_root.data(), root, frame_root.size());
    const bool shorter = frames > 0.0f && frames < 1.0f;
    if (frame_gravity || shorter) {
        SetField(frame_root.data(), RootGravity, Field<Vector>(root, RootFrameGravity));
    }
    if (shorter) {
        SetField(frame_root.data(), RootAir, Field<Vector>(root, RootAir) * (1.0f / frames));
    }
    const auto whole_step = [&] {
        SetField(cloth.object, Root, frame_root.data());
        Core::Recompiled::Call(cloth.step, cloth.object);
        SetField(cloth.object, Root, root);
    };
    if (!shorter || cloth.nodes == 0) {
        whole_step();
        return;
    }
    Record& record = RecordOf(cloth.object);
    const s32 updates = Field<s32>(root, RootUpdates);
    const bool settles = std::exchange(record.updates, updates) == updates;
    if (settles || Field<s32>(root, RootPause) > 0) {
        // The game settles a cloth it has just placed with many steps in one update.
        whole_step();
        record.Forget();
        return;
    }
    static thread_local std::vector<Vector> animated;
    animated.resize(cloth.nodes);
    const auto pose =
        reinterpret_cast<PoseFunction>(const_cast<u8*>(Hooks::Code(g_module_base, cloth.pose)));
    Core::Recompiled::Call(pose, cloth.object, &animated[0].x, u8{1}, u8{0});
    Axes axes;
    for (u32 i = 0; i < axes.size(); i++) {
        const auto axis = Field<Vector>(root, RootAxes + i * sizeof(Vector));
        axes[i] = axis * (1.0f / std::sqrt(Dot(axis, axis)));
    }
    if (!record.Continues(cloth)) {
        record.Restart(cloth, animated, axes, frames);
    }
    const WaveTurns turns{cloth, frames};
    record.Step(cloth, animated, axes, frames, whole_step);
}

void PS4_SYSV_ABI StepCloth(u8* object) {
    const s32 columns = Field<s32>(object, ClothColumns);
    // At 30 fps and below, a step of a cloth takes the gravity of one 30 fps frame: a share of it
    // is too light to hold a dress down.
    Run({.object = object,
         .step = g_cloth_step,
         .pose = ClothPose,
         .nodes = static_cast<size_t>(std::max(Field<s32>(object, Rows) * columns, 0)),
         .places = Field<Vector*>(object, ClothPlaces),
         .speeds = Field<Vector*>(object, ClothSpeeds),
         .waves = Field<u8*>(object, ClothWaves),
         .wave_lists = columns},
        true);
}

void PS4_SYSV_ABI StepScarf(u8* object) {
    Run({.object = object,
         .step = g_scarf_step,
         .pose = ScarfPose,
         .nodes = static_cast<size_t>(std::max(Field<s32>(object, Rows) * 2, 0)),
         .places = Field<Vector*>(object, ScarfPlaces),
         .speeds = Field<Vector*>(object, ScarfSpeeds),
         .waves = object + ScarfWaves,
         .wave_lists = ScarfWaveCount},
        false);
}

} // namespace

bool Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    g_module_base = module_base;
    const auto replace = [&](const Hooks::Entry& entry, StepFunction target,
                             StepFunction& original) {
        const void* step = nullptr;
        if (Hooks::Replace(module_base, entry, c, capacity, reinterpret_cast<const void*>(target),
                           &step) != Hooks::Result::Hooked) {
            return false;
        }
        original = reinterpret_cast<StepFunction>(const_cast<void*>(step));
        return true;
    };
    if (!replace(ClothEntry, &StepCloth, g_cloth_step) ||
        !replace(ScarfEntry, &StepScarf, g_scarf_step)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the cloth's step is not the expected code");
        return false;
    }
    return true;
}

} // namespace Gr2Port::ClothStep
