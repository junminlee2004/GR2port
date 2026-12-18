// SPDX-FileCopyrightText: Copyright 2025-2026 shadPS4 Emulator Project
// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <map>
#include <common/path_util.h>
#include <common/scm_rev.h>
#include <toml.hpp>
#include "common/assert.h"
#include "common/logging/formatter.h"
#include "common/logging/log.h"
#include "core_settings.h"
#include "emulator_state.h"
#include "graphics/gr2port/settings.h"

#include <SDL3/SDL_messagebox.h>

using json = nlohmann::json;

// ── Singleton storage ─────────────────────────────────────────────────
std::shared_ptr<CoreSettingsImpl> CoreSettingsImpl::s_instance = nullptr;
std::mutex CoreSettingsImpl::s_mutex;

// ── nlohmann helpers for std::filesystem::path ───────────────────────
namespace nlohmann {
template <>
struct adl_serializer<std::filesystem::path> {
    static void to_json(json& j, const std::filesystem::path& p) {
        const auto u8 = p.u8string();
        j = std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
    }
    static void from_json(const json& j, std::filesystem::path& p) {
        const std::string s = j.get<std::string>();
        p = std::filesystem::path(
            std::u8string_view(reinterpret_cast<const char8_t*>(s.data()), s.size()));
    }
};
} // namespace nlohmann

namespace toml {
// why is it so hard to avoid exceptions with this library
template <typename T>
std::optional<T> get_optional(const toml::value& v, const std::string& key) {
    if (!v.is_table())
        return std::nullopt;
    const auto& tbl = v.as_table();
    auto it = tbl.find(key);
    if (it == tbl.end())
        return std::nullopt;

    if constexpr (std::is_same_v<T, int>) {
        if (it->second.is_integer()) {
            return static_cast<int>(toml::get<int>(it->second));
        }
    } else if constexpr (std::is_same_v<T, unsigned int>) {
        if (it->second.is_integer()) {
            return static_cast<u32>(toml::get<unsigned int>(it->second));
        }
    } else if constexpr (std::is_same_v<T, unsigned long long>) {
        if (it->second.is_integer()) {
            return static_cast<long long>(toml::get<unsigned long long>(it->second));
        }
    } else if constexpr (std::is_same_v<T, double>) {
        if (it->second.is_floating()) {
            return toml::get<double>(it->second);
        }
    } else if constexpr (std::is_same_v<T, std::string>) {
        if (it->second.is_string()) {
            return toml::get<std::string>(it->second);
        }
    } else if constexpr (std::is_same_v<T, std::filesystem::path>) {
        if (it->second.is_string()) {
            return toml::get<std::string>(it->second);
        }
    } else if constexpr (std::is_same_v<T, bool>) {
        if (it->second.is_boolean()) {
            return toml::get<bool>(it->second);
        }
    } else {
        static_assert([] { return false; }(), "Unsupported type in get_optional<T>");
    }

    return std::nullopt;
}

} // namespace toml

// ── Helpers ───────────────────────────────────────────────────────────

void CoreSettingsImpl::PrintChangedSummary(const std::vector<std::string>& changed) {
    if (changed.empty()) {
        return;
    }
    LOG_DEBUG(Config, "Game-specific overrides applied:");
    for (const auto& k : changed)
        LOG_DEBUG(Config, "    * {}", k);
}

// ── Singleton ────────────────────────────────────────────────────────
CoreSettingsImpl::CoreSettingsImpl() = default;

CoreSettingsImpl::~CoreSettingsImpl() {}

std::shared_ptr<CoreSettingsImpl> CoreSettingsImpl::GetInstance() {
    std::lock_guard lock(s_mutex);
    if (!s_instance)
        s_instance = std::make_shared<CoreSettingsImpl>();
    return s_instance;
}

void CoreSettingsImpl::SetInstance(std::shared_ptr<CoreSettingsImpl> instance) {
    std::lock_guard lock(s_mutex);
    s_instance = std::move(instance);
}

// --------------------
// General helpers
// --------------------
std::filesystem::path CoreSettingsImpl::GetFontsDir() {
    return m_general.font_dir.value;
}

void CoreSettingsImpl::SetFontsDir(const std::filesystem::path& dir) {
    m_general.font_dir.value = dir;
}

std::filesystem::path CoreSettingsImpl::GetAddonInstallDir() {
    return m_general.addon_install_dir.value;
}

void CoreSettingsImpl::SetAddonInstallDir(const std::filesystem::path& dir) {
    m_general.addon_install_dir.value = dir;
}

// ── Game-specific override management ────────────────────────────────
void CoreSettingsImpl::ClearGameSpecificOverrides() {
    ClearGroupOverrides(m_general);
    ClearGroupOverrides(m_network);
    ClearGroupOverrides(m_log);
    ClearGroupOverrides(m_debug);
    ClearGroupOverrides(m_input);
    ClearGroupOverrides(m_audio);
    ClearGroupOverrides(m_gpu);
}

namespace {
// The file's contents, or an empty object for no file or one that does not parse.
json ReadFile(const std::filesystem::path& path) {
    std::ifstream in{path};
    if (!in.good()) {
        return json::object();
    }
    json root = json::parse(in, nullptr, false);
    return root.is_object() ? root : json::object();
}
} // namespace

bool CoreSettingsImpl::Save(const std::string& serial) {
    try {
        // ── Global config.json ─────────────────────────────────────
        const auto path = Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "config.json";

        SetConfigVersion(Common::g_scm_rev);

        json j;
        j["General"] = m_general;
        j["Network"] = m_network;
        j["Log"] = m_log;
        j["Debug"] = m_debug;
        j["Input"] = m_input;
        j["Audio"] = m_audio;
        j["GPU"] = m_gpu;
        // The file holds these sections and GR2port's own, each with the keys this build reads.
        // What else it held, from other builds, is left out.
        j.update(Gr2Port::Settings::StoredSections(ReadFile(path)));

        std::ofstream out(path);
        if (!out) {
            LOG_ERROR(Config, "Failed to open config for writing: {}", path.string());
            return false;
        }
        out << std::setw(2) << j;
        return !out.fail();
    } catch (const std::exception& e) {
        LOG_ERROR(Config, "Error saving settings: {}", e.what());
        return false;
    }
}

// ── Load ──────────────────────────────────────────────────────────────

bool CoreSettingsImpl::Load(const std::string& serial) {
    // A newly loaded profile replaces, rather than extends, the previous profile.
    ClearGameSpecificOverrides();

    try {
        // Games have no settings files of their own: config.json alone holds them.
        if (!serial.empty()) {
            return false;
        }
        // ── Global config ──────────────────────────────────────────
        const auto userDir = Common::FS::GetUserPath(Common::FS::PathType::UserDir);
        const auto configPath = userDir / "config.json";

        if (std::ifstream in{configPath}; in.good()) {
            json gj;
            in >> gj;

            auto mergeGroup = [&gj](auto& group, const char* section) {
                if (!gj.contains(section))
                    return;
                json current = group;
                current.update(gj.at(section));
                group = current.get<std::remove_reference_t<decltype(group)>>();
            };

            mergeGroup(m_general, "General");
            mergeGroup(m_network, "Network");
            mergeGroup(m_log, "Log");
            mergeGroup(m_debug, "Debug");
            mergeGroup(m_input, "Input");
            mergeGroup(m_audio, "Audio");
            mergeGroup(m_gpu, "GPU");
        } else {
            if (std::filesystem::exists(Common::FS::GetUserPath(Common::FS::PathType::UserDir) /
                                        "config.toml")) {
                SDL_MessageBoxButtonData btns[2]{
                    {0, 0, "Update"},
                    {0, 1, "Defaults"},
                };
                SDL_MessageBoxData msg_box{
                    0,
                    nullptr,
                    "Config Migration",
                    "The GR2port config backend has been updated, and you only have "
                    "the old version of the config. Do you wish to update it "
                    "automatically, or continue with the default config?",
                    2,
                    btns,
                    nullptr,
                };
                int result = 1;
                SDL_ShowMessageBox(&msg_box, &result);
                if (result == 0) {
                    if (TransferSettings()) {
                        Save();
                        return true;
                    } else {
                        SDL_ShowSimpleMessageBox(0, "Config Migration",
                                                 "Error transferring settings, exiting.", nullptr);
                        std::quick_exit(1);
                    }
                }
            }
            SetDefaultValues();
            Save();
        }
        if (GetConfigVersion() != Common::g_scm_rev) {
            Save();
        }
        return true;
    } catch (const std::exception& e) {
        UNREACHABLE_MSG("Error loading settings: {}", e.what());
        return false;
    }
}

void CoreSettingsImpl::SetDefaultValues() {
    m_general = GeneralSettings{};
    m_network = NetworkSettings{};
    m_log = LogSettings{};
    m_debug = DebugSettings{};
    m_input = InputSettings{};
    m_audio = AudioSettings{};
    m_gpu = GPUSettings{};
}

bool CoreSettingsImpl::TransferSettings() {
    toml::value og_data;
    json new_data = json::object();
    try {
        auto path = Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "config.toml";
        std::ifstream ifs;
        ifs.exceptions(std::ifstream::failbit | std::ifstream::badbit);
        ifs.open(path, std::ios_base::binary);
        og_data = toml::parse(ifs, std::string{fmt::UTF(path.filename().u8string()).data});
    } catch (std::exception& ex) {
        fmt::print("Got exception trying to load config file. Exception: {}\n", ex.what());
        return false;
    }
    auto setFromToml = [&]<typename T>(Setting<T>& n, toml::value const& t, std::string k) {
        n = toml::get_optional<T>(t, k).value_or(n.default_value);
    };
    if (og_data.contains("General")) {
        const toml::value& general = og_data.at("General");
        auto& s = m_general;

        setFromToml(s.volume_slider, general, "volumeSlider");
        setFromToml(s.neo_mode, general, "isPS4Pro");
        setFromToml(s.dev_kit_mode, general, "isDevKit");
        setFromToml(s.trophy_popup_disabled, general, "isTrophyPopupDisabled");
        setFromToml(s.trophy_notification_duration, general, "trophyNotificationDuration");
        setFromToml(s.show_splash, general, "showSplash");
        setFromToml(s.trophy_notification_side, general, "sideTrophy");
        setFromToml(s.font_dir, general, "fontsPath");
        // setFromToml(, general, "userName");
        // setFromToml(s.defaultControllerID, general, "defaultControllerID");
    }

    if (og_data.contains("Log")) {
        const toml::value& log = og_data.at("Log");
        auto& s = m_log;

        setFromToml(s.append, log, "append");
        setFromToml(s.enable, log, "enable");
        setFromToml(s.filter, log, "filter");
        setFromToml(s.max_skip_duration, log, "maxSkipDuration");
        setFromToml(s.size_limit, log, "sizeLimit");
        setFromToml(s.skip_duplicate, log, "skipDuplicate");
        setFromToml(s.sync, log, "sync");
#ifdef _WIN32
        setFromToml(s.type, log, "type");
#endif
    }

    if (og_data.contains("General")) {
        const toml::value& general = og_data.at("General");
        auto& s = m_log;

        setFromToml(s.filter, general, "logFilter");
        setFromToml(s.skip_duplicate, general, "isIdenticalLogGrouped");
        Setting<std::string> logType("sync");
        setFromToml(logType, general, "logType");
        if (logType.get() == "sync") {
            s.sync = true;
        } else {
            s.sync = false;
        }
    }

    if (og_data.contains("Debug")) {
        const toml::value& debug = og_data.at("Debug");
        auto& s = m_log;

        setFromToml(s.enable, debug, "logEnabled");
    }

    if (og_data.contains("Input")) {
        const toml::value& input = og_data.at("Input");
        auto& s = m_input;

        setFromToml(s.cursor_state, input, "cursorState");
        setFromToml(s.cursor_hide_timeout, input, "cursorHideTimeout");
        setFromToml(s.use_special_pad, input, "useSpecialPad");
        setFromToml(s.special_pad_class, input, "specialPadClass");
        setFromToml(s.motion_controls_enabled, input, "isMotionControlsEnabled");
        setFromToml(s.gyro_swap_yaw_roll, input, "gyroSwapYawRoll");
        setFromToml(s.gyro_invert_yaw, input, "gyroInvertYaw");
        setFromToml(s.gyro_invert_x, input, "gyroInvertX");
        setFromToml(s.gyro_invert_roll, input, "gyroInvertRoll");
        setFromToml(s.use_unified_input_config, input, "useUnifiedInputConfig");
        setFromToml(s.background_controller_input, input, "backgroundControllerInput");
        setFromToml(s.ime_accessibility_enabled, input, "imeAccessibilityEnabled");
        setFromToml(s.ime_url_mail_short_panel, input, "imeUrlMailShortPanel");
        setFromToml(s.usb_device_backend, input, "usbDeviceBackend");
    }

    if (og_data.contains("Audio")) {
        const toml::value& audio = og_data.at("Audio");
        auto& s = m_audio;

        setFromToml(s.sdl_mic_device, audio, "micDevice");
        setFromToml(s.sdl_main_output_device, audio, "mainOutputDevice");
        setFromToml(s.sdl_padSpk_output_device, audio, "padSpkOutputDevice");
    }

    if (og_data.contains("GPU")) {
        const toml::value& gpu = og_data.at("GPU");
        auto& s = m_gpu;

        setFromToml(s.internal_screen_width, gpu, "internalScreenWidth");
        setFromToml(s.internal_screen_height, gpu, "internalScreenHeight");
    }

    if (og_data.contains("Debug")) {
        const toml::value& debug = og_data.at("Debug");
        auto& s = m_debug;

        setFromToml(s.debug_dump, debug, "DebugDump");
        setFromToml(m_general.show_fps_counter, debug, "showFpsCounter");
    }

    if (og_data.contains("Settings")) {
        const toml::value& settings = og_data.at("Settings");
        auto& s = m_general;
        setFromToml(s.console_language, settings, "consoleLanguage");
    }

    if (og_data.contains("GUI")) {
        const toml::value& gui = og_data.at("GUI");
        auto& s = m_general;

        // Transfer addon install directory
        try {
            std::string addon_install_dir_str;
            if (gui.contains("addonInstallDir")) {
                const auto& addon_value = gui.at("addonInstallDir");
                if (addon_value.is_string()) {
                    addon_install_dir_str = toml::get<std::string>(addon_value);
                    if (!addon_install_dir_str.empty()) {
                        s.addon_install_dir.value = std::filesystem::path{addon_install_dir_str};
                    }
                }
            }
        } catch (const std::exception& e) {
            LOG_WARNING(Config, "Failed to transfer addon install directory: {}", e.what());
        }
    }
    if (og_data.contains("General")) {
        const toml::value& general = og_data.at("General");
        auto& s = m_general;
        // Transfer font install directory
        try {
            std::string font_install_dir_str;
            if (general.contains("fontsPath")) {
                const auto& font_value = general.at("fontsPath");
                if (font_value.is_string()) {
                    font_install_dir_str = toml::get<std::string>(font_value);
                    if (!font_install_dir_str.empty()) {
                        s.font_dir.value = std::filesystem::path{font_install_dir_str};
                    }
                }
            }
        } catch (const std::exception& e) {
            LOG_WARNING(Config, "Failed to transfer font install directory: {}", e.what());
        }
    }

    return true;
}

std::vector<std::string> CoreSettingsImpl::GetAllOverrideableKeys() const {
    std::vector<std::string> keys;
    auto addGroup = [&keys](const auto& fields) {
        for (const auto& item : fields)
            keys.push_back(item.key);
    };
    addGroup(m_general.GetOverrideableFields());
    addGroup(m_network.GetOverrideableFields());
    addGroup(m_log.GetOverrideableFields());
    addGroup(m_debug.GetOverrideableFields());
    addGroup(m_input.GetOverrideableFields());
    addGroup(m_audio.GetOverrideableFields());
    addGroup(m_gpu.GetOverrideableFields());
    return keys;
}

json CoreSettingsImpl::GetGroupValues(std::string_view section) const {
    return VisitGroup(*this, section, [this]<typename Group>(const Group& group) -> json {
        if (m_configMode == ConfigMode::Clean) {
            return Group{};
        }
        json values = group;
        if (m_configMode == ConfigMode::Default) {
            for (const auto& item : group.GetOverrideableFields()) {
                values[item.key] = item.get_for_save(&group);
            }
        }
        return values;
    });
}

bool CoreSettingsImpl::SetGroupValues(std::string_view section, const json& values, bool specific) {
    try {
        return VisitGroup(*this, section, [&](auto& group) {
            json current = group;
            // Only the overrideable fields take a per-game value.
            json writable = current;
            if (specific) {
                writable = json::object();
                SaveGroupGameSpecific(group, writable);
            }
            json accepted = json::object();
            for (const auto& [key, value] : values.items()) {
                if (!writable.contains(key)) {
                    continue;
                }
                const json& old = current.at(key);
                if (value.type() != old.type() && !(value.is_number() && old.is_number())) {
                    LOG_ERROR(Config, "{}.{} takes a {}, not a {}", section, key, old.type_name(),
                              value.type_name());
                    return false;
                }
                accepted[key] = value;
            }
            if (specific) {
                std::vector<std::string> changed;
                ApplyGroupOverrides(group, accepted, changed);
            } else {
                // Converted into a copy so that a failed conversion leaves the group as it was.
                current.update(accepted);
                auto updated = group;
                current.get_to(updated);
                group = std::move(updated);
            }
            return accepted.size() == values.size();
        });
    } catch (const std::exception& e) {
        LOG_ERROR(Config, "Error setting {} values: {}", section, e.what());
        return false;
    }
}
