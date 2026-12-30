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
#include "graphics/gr2port/game_clock.h"
#include "graphics/gr2port/game_memory.h"
#include "graphics/gr2port/hooks.h"

namespace Gr2Port::ClothStep {

namespace {

using StepFunction = void PS4_SYSV_ABI (*)(u8* object);

// The frames per second the steps are made for.
constexpr float GameRate = 30.0f;

// The steps of the game's two kinds of cloth: FUN_014f2280(cloth) and FUN_015040c0(scarf).
constexpr Hooks::Entry ClothEntry{0x14f2280, 6, Hooks::FramePrologue};
constexpr Hooks::Entry ScarfEntry{0x15040c0, 6, Hooks::FramePrologue};

// Fields of both kinds. A cloth has Columns of Rows nodes, and a scarf has two nodes in each of its
// Rows. The first node of each column and the first row of a scarf are fixed to the wearer.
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

// The root of a character's cloth. RootFrameGravity is for a 30 fps frame, RootGravity for the
// step. While RootPause is above 0, the steps only put the cloth at its animated place.
constexpr u32 RootBytes = 0x150;
constexpr u32 RootUpdates = 0x2c;
constexpr u32 RootFrameGravity = 0x50;
constexpr u32 RootGravity = 0x80;
constexpr u32 RootAir = 0x90;
constexpr u32 RootPause = 0x138;

// The game puts a cloth farther away than this back at its animated place.
constexpr float LostDistance = 1e5f;
// The share of the game's whole step in a node's place. The rest is the node's last place moved on
// by this step's share of the whole step, so frames next to each other stay together.
constexpr float WholeStepShare = 0.4f;
// A step starts from the cloth's mean state around one 30 fps frame ago, up to this many frames
// before and after.
constexpr double MeanReach = 0.4;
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

// One kind of cloth, and an object of it.
struct Cloth {
    u8* object;
    bool scarf;
    StepFunction step;
    s32 rows;
    size_t nodes;
    Vector* places;
    Vector* speeds;
    u8* waves;
    s32 wave_lists;

    bool IsFixed(size_t node) const {
        return scarf ? node < 2 : node % static_cast<size_t>(rows) == 0;
    }
};

// The game's step moves a cloth by a whole 30 fps frame from its places and its last move. Each
// shorter step runs it from where the cloth was one 30 fps frame ago, so the cloth meets the same
// lengths, drag and wearer as at 30 fps.
class Record {
public:
    std::chrono::steady_clock::time_point used{};
    s32 updates = -1;

    /// Whether the cloth is where the last step left it, so nothing else moved it since.
    bool Continues(const Cloth& cloth) const {
        return !moments.empty() && moments.back().places.size() == cloth.nodes &&
               std::memcmp(moments.back().places.data(), cloth.places,
                           cloth.nodes * sizeof(Vector)) == 0;
    }

    void Forget() {
        moments.clear();
    }

    /// Takes the cloth's places and its speeds, which are moves in a whole 30 fps frame.
    void Restart(const Cloth& cloth) {
        moments.clear();
        for (const float age : {3.0f, 0.0f}) {
            std::vector<Vector> places(cloth.places, cloth.places + cloth.nodes);
            for (size_t i = 0; age > 0.0f && i < cloth.nodes; i++) {
                places[i] = places[i] - cloth.speeds[i] * age;
            }
            moments.push_back({time - age, std::move(places)});
        }
    }

    /// Moves the cloth by one step of frames 30 fps frames.
    void Step(const Cloth& cloth, float frames, const auto& whole_step) {
        time += frames;
        const double reach = std::min(MeanReach, 1.0 - frames);
        MeanAround(time - 1.0, reach, before);
        MeanAround(time - 2.0, reach, earlier);
        for (size_t i = 0; i < cloth.nodes; i++) {
            cloth.places[i] = before[i];
            cloth.places[i].w = 1.0f;
            cloth.speeds[i] = before[i] - earlier[i];
        }
        whole_step();
        const std::vector<Vector>& last = moments.back().places;
        for (size_t i = 0; i < cloth.nodes; i++) {
            if (cloth.IsFixed(i)) {
                continue;
            }
            // The move in this step, at the speed that the whole step has halfway through it.
            const Vector speed = cloth.places[i] - before[i];
            const Vector gain = speed - (before[i] - earlier[i]);
            const Vector on = last[i] + speed * frames + gain * (0.5f * frames * (1.0f - frames));
            const Vector rest = cloth.places[i] - on;
            if (!(Dot(rest, rest) < LostDistance * LostDistance)) {
                Forget();
                return;
            }
            cloth.places[i] = on + rest * WholeStepShare;
            cloth.places[i].w = 1.0f;
            cloth.speeds[i] = cloth.places[i] - before[i];
        }
        while (moments[1].time < time - Oldest) {
            moments.erase(moments.begin());
        }
        moments.push_back({time, {cloth.places, cloth.places + cloth.nodes}});
    }

private:
    struct Moment {
        double time;
        std::vector<Vector> places;
    };

    /// Adds share of the places at a time to sum.
    void AddPlaces(double at, float share, std::vector<Vector>& sum) const {
        size_t next = 1;
        while (next + 1 < moments.size() && moments[next].time < at) {
            next++;
        }
        const Moment& from = moments[next - 1];
        const Moment& to = moments[next];
        const float way = static_cast<float>((at - from.time) / (to.time - from.time));
        for (size_t i = 0; i < sum.size(); i++) {
            sum[i] =
                sum[i] + from.places[i] * ((1.0f - way) * share) + to.places[i] * (way * share);
        }
    }

    /// The mean places from reach before a time to reach after it.
    void MeanAround(double at, double reach, std::vector<Vector>& mean) const {
        mean.assign(moments.back().places.size(), Vector{});
        for (const double part : {-0.75, -0.25, 0.25, 0.75}) {
            AddPlaces(at + part * reach, 0.25f, mean);
        }
    }

    // How far back a step looks, in 30 fps frames.
    static constexpr double Oldest = 2.0 + MeanReach;

    // Counts 30 fps frames.
    double time = 0.0;
    std::vector<Moment> moments;
    std::vector<Vector> before;
    std::vector<Vector> earlier;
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

void Run(const Cloth& cloth) {
    const float frames = Field<float>(Hooks::Code(g_module_base, StepTime), 0) * GameRate;
    const u8* const root = Field<const u8*>(cloth.object, Root);
    // The step reads the root only. This copy holds the amounts for a whole 30 fps frame.
    alignas(32) std::array<u8, RootBytes> frame_root;
    std::memcpy(frame_root.data(), root, frame_root.size());
    const bool shorter = frames > 0.0f && frames < 1.0f;
    // At 30 fps and below, a cloth takes the gravity of one 30 fps frame: a share of it is too
    // light to hold a dress down.
    if (!cloth.scarf || shorter) {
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
    if (!record.Continues(cloth)) {
        record.Restart(cloth);
    }
    const WaveTurns turns{cloth, frames};
    record.Step(cloth, frames, whole_step);
}

void PS4_SYSV_ABI StepCloth(u8* object) {
    const s32 rows = Field<s32>(object, Rows);
    const s32 columns = Field<s32>(object, ClothColumns);
    Run({.object = object,
         .scarf = false,
         .step = g_cloth_step,
         .rows = rows,
         .nodes = static_cast<size_t>(std::max(rows * columns, 0)),
         .places = Field<Vector*>(object, ClothPlaces),
         .speeds = Field<Vector*>(object, ClothSpeeds),
         .waves = Field<u8*>(object, ClothWaves),
         .wave_lists = columns});
}

void PS4_SYSV_ABI StepScarf(u8* object) {
    const s32 rows = Field<s32>(object, Rows);
    Run({.object = object,
         .scarf = true,
         .step = g_scarf_step,
         .rows = rows,
         .nodes = static_cast<size_t>(std::max(rows * 2, 0)),
         .places = Field<Vector*>(object, ScarfPlaces),
         .speeds = Field<Vector*>(object, ScarfSpeeds),
         .waves = object + ScarfWaves,
         .wave_lists = ScarfWaveCount});
}

} // namespace

void Install(VAddr module_base, Xbyak::CodeGenerator& c, size_t capacity) {
    g_module_base = module_base;
    if (!Hooks::Replace(module_base, ClothEntry, c, capacity, &StepCloth, g_cloth_step) ||
        !Hooks::Replace(module_base, ScarfEntry, c, capacity, &StepScarf, g_scarf_step)) {
        LOG_ERROR(Render_Vulkan, "GR2port: the cloth's step is not the expected code");
    }
}

} // namespace Gr2Port::ClothStep
