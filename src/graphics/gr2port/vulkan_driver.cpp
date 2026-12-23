// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#ifdef __ANDROID__
#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>

#include <adrenotools/driver.h>
#include <dirent.h>
#include <dlfcn.h>
#include <drm/drm.h>
#include <fcntl.h>
#include <nlohmann/json.hpp>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

#include <cstdlib>

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/vulkan_driver.h"

namespace Gr2Port {

#if defined(__linux__) && defined(ARCH_ARM64)
void SetMesaOptions() {
    // panvk-kbase, a PanVK that a player may install, keeps its decoded BC textures in a lossy
    // compression by default.
    setenv("PANVK_BC_AFRC", "0", 0);
    // The Xclipse does not read BC7: RADV then stores it as ASTC, closer to the texture than its
    // default BC3 and slower to load.
    setenv("RADV_XCLIPSE_BC7_ASTC", "1", 0);
    // Turnip times each render pass tiled and direct and keeps the faster, also for passes of a few
    // indirect draws, which its default leaves direct.
    setenv("TU_AUTOTUNE_ALGO", "profiled", 0);
    setenv("TU_AUTOTUNE_FLAGS", "tune_small", 0);
    // Turnip bins the next tiled pass while the GPU draws this one.
    setenv("tu_allow_concurrent_binning", "true", 0);
    // Turnip asks for the window's buffers in the GPU's compressed layout, as Qualcomm's driver
    // does (android/turnip/swapchain-ubwc.patch).
    setenv("TU_SWAPCHAIN_UBWC", "1", 0);
}
#endif

#ifdef __ANDROID__
namespace {

// Whether one of the device's DRM render nodes belongs to the kernel driver of this name.
bool HasDrmDriver(const char* name) {
    DIR* const nodes = opendir("/dev/dri");
    if (nodes == nullptr) {
        return false;
    }
    bool found = false;
    while (const dirent* const node = readdir(nodes)) {
        if (std::strncmp(node->d_name, "renderD", 7) != 0) {
            continue;
        }
        const int fd = open((std::string{"/dev/dri/"} + node->d_name).c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            continue;
        }
        // The kernel fills at most name_len characters and ends none.
        char driver[64]{};
        drm_version version{};
        version.name = driver;
        version.name_len = sizeof(driver) - 1;
        found = ioctl(fd, DRM_IOCTL_VERSION, &version) == 0 && std::strcmp(driver, name) == 0;
        close(fd);
        if (found) {
            break;
        }
    }
    closedir(nodes);
    return found;
}

// The Adreno's chip from its kernel driver (KGSL): core, major and minor revision and patch, a
// byte each. 0 without KGSL.
uint32_t AdrenoChip() {
    // KGSL's struct kgsl_devinfo and struct kgsl_device_getproperty (msm_kgsl.h).
    struct DeviceInfo {
        unsigned int device_id;
        unsigned int chip_id;
        unsigned int mmu_enabled;
        unsigned long gmem_gpubaseaddr;
        unsigned int gpu_id;
        size_t gmem_sizebytes;
    };
    struct GetProperty {
        unsigned int type;
        void* value;
        size_t sizebytes;
    };
    const int fd = open("/dev/kgsl-3d0", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        return 0;
    }
    DeviceInfo info{};
    // KGSL_PROP_DEVICE_INFO by IOCTL_KGSL_DEVICE_GETPROPERTY.
    GetProperty property{0x1, &info, sizeof(info)};
    const bool told = ioctl(fd, _IOWR(0x09, 0x2, GetProperty), &property) == 0;
    close(fd);
    return told ? info.chip_id : 0;
}

// Mesa's driver for the GPU, told by its kernel driver: PanVK on a Mali (kbase), RADV on an Xclipse
// (amdgpu), Turnip Peanuts on an Adreno 8xx (core 0x44), which the bundled Turnip does not know or
// draws with artifacts, and Turnip on any other Adreno (KGSL).
enum class MesaDriver { Turnip, PanVK, Radv, TurnipPeanuts };

MesaDriver DriverOfGpu() {
    static const MesaDriver driver = [] {
        if (access("/dev/mali0", F_OK) == 0) {
            return MesaDriver::PanVK;
        }
        if (HasDrmDriver("amdgpu")) {
            return MesaDriver::Radv;
        }
        return AdrenoChip() >> 24 == 0x44 ? MesaDriver::TurnipPeanuts : MesaDriver::Turnip;
    }();
    return driver;
}

// In MesaDriver's order.
constexpr std::array MesaLibraries{"libvulkan_freedreno.so", "libvulkan_panfrost.so",
                                   "libvulkan_radeon.so", "libvulkan_freedreno_a8xx.so"};
constexpr std::array MesaNames{"Turnip", "PanVK", "RADV", "Turnip Peanuts"};

// The installed drivers, each in its own folder, and the file that names the chosen one, in the
// app's internal files folder: the only place it may load code from.
std::filesystem::path DriversFolder() {
    const char* const code = std::getenv("GR2PORT_CODE_DIR");
    return code != nullptr ? std::filesystem::path{code} / "drivers" : std::filesystem::path{};
}

// Which drivers the loader tried and which draws, logged later: the launcher opens the loader
// before the log's file.
std::string g_opened_driver;

// Android's Vulkan loader for the renderer: a copy of the system's in which libadrenotools loads
// the installed driver the player chose, else Mesa's for the GPU, else the system's.
PFN_vkGetInstanceProcAddr OpenAndroidLoader() {
    const auto mesa = static_cast<size_t>(DriverOfGpu());
    SetMesaOptions();
    const char* const native = std::getenv("GR2PORT_NATIVE_DIR");
    const auto open = [native](const std::string& name, const std::string& folder,
                               const std::string& library) -> void* {
        void* const opened =
            adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM, nullptr, native,
                                       (folder + "/").c_str(), library.c_str(), nullptr, nullptr);
        g_opened_driver += name + (opened != nullptr ? " draws" : " did not load; ");
        return opened;
    };
    const std::string chosen = ChosenDriver();
    void* loader = nullptr;
    if (native != nullptr && chosen != SystemDriver) {
        for (const InstalledDriver& installed : InstalledDrivers()) {
            if (installed.folder == chosen) {
                loader = open(installed.name, (DriversFolder() / installed.folder).string(),
                              installed.library);
            }
        }
        if (loader == nullptr) {
            loader = open(MesaNames[mesa], native, MesaLibraries[mesa]);
        }
    }
    if (loader == nullptr) {
        g_opened_driver += "the system driver draws";
        loader = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    }
    return loader != nullptr
               ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(loader, "vkGetInstanceProcAddr"))
               : nullptr;
}

} // namespace

PFN_vkGetInstanceProcAddr AndroidLoader() {
    static const PFN_vkGetInstanceProcAddr loader = OpenAndroidLoader();
    return loader;
}

const std::string& OpenedDriver() {
    return g_opened_driver;
}

bool TurnipLoads() {
    static const bool loads = [] {
        // Only the bundled Turnip has Max GPU Clock (TU_KGSL_PWR); another GPU's loader stays shut
        // until the renderer starts.
        const auto get_proc = DriverOfGpu() == MesaDriver::Turnip ? AndroidLoader() : nullptr;
        if (get_proc == nullptr) {
            return false;
        }
        vk::detail::DispatchLoaderDynamic dispatch;
        dispatch.init(get_proc);
        const vk::ApplicationInfo application{
            .pApplicationName = "GR2port",
            .apiVersion = VK_API_VERSION_1_3,
        };
        const auto [result, instance] =
            vk::createInstance({.pApplicationInfo = &application}, nullptr, dispatch);
        if (result != vk::Result::eSuccess) {
            return false;
        }
        dispatch.init(instance);
        const auto [listed, gpus] = instance.enumeratePhysicalDevices(dispatch);
        const bool turnip =
            listed == vk::Result::eSuccess &&
            std::ranges::any_of(gpus, [&](const vk::PhysicalDevice gpu) {
                return gpu.getProperties2<vk::PhysicalDeviceProperties2,
                                          vk::PhysicalDeviceDriverProperties>(dispatch)
                           .get<vk::PhysicalDeviceDriverProperties>()
                           .driverID == vk::DriverId::eMesaTurnip;
            });
        instance.destroy(nullptr, dispatch);
        return turnip;
    }();
    return loads;
}

std::vector<InstalledDriver> InstalledDrivers() {
    std::vector<InstalledDriver> drivers;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator{DriversFolder(), error}) {
        // The launcher unpacks a package into a folder whose name starts with a dot first.
        const std::string folder = entry.path().filename().string();
        std::ifstream file{entry.path() / "meta.json"};
        if (folder.starts_with('.') || !file) {
            continue;
        }
        const auto meta = nlohmann::json::parse(file, nullptr, false);
        const auto text = [&meta](const char* key) {
            return meta.is_object() && meta.contains(key) && meta[key].is_string()
                       ? meta[key].get<std::string>()
                       : std::string{};
        };
        InstalledDriver driver{folder, text("name"), text("libraryName")};
        if (!driver.library.empty()) {
            if (driver.name.empty()) {
                driver.name = driver.library;
            }
            drivers.push_back(std::move(driver));
        }
    }
    // The launcher numbers the folders as it installs.
    std::ranges::sort(drivers, [](const InstalledDriver& a, const InstalledDriver& b) {
        return std::pair{a.folder.size(), a.folder} < std::pair{b.folder.size(), b.folder};
    });
    return drivers;
}

std::string_view BundledDriver() {
    return MesaNames[static_cast<size_t>(DriverOfGpu())];
}

std::string ChosenDriver() {
    std::ifstream file{DriversFolder() / "chosen"};
    std::string chosen;
    std::getline(file, chosen);
    if (chosen == SystemDriver) {
        return chosen;
    }
    const auto drivers = InstalledDrivers();
    return std::ranges::any_of(
               drivers, [&](const InstalledDriver& driver) { return driver.folder == chosen; })
               ? chosen
               : std::string{};
}

bool ChooseDriver(std::string_view driver) {
    std::error_code error;
    std::filesystem::create_directories(DriversFolder(), error);
    std::ofstream file{DriversFolder() / "chosen"};
    file << driver << '\n';
    return file.good();
}

void DeleteDriver(std::string_view folder) {
    const auto drivers = InstalledDrivers();
    if (std::ranges::none_of(
            drivers, [&](const InstalledDriver& driver) { return driver.folder == folder; })) {
        return;
    }
    if (ChosenDriver() == folder) {
        ChooseDriver({});
    }
    std::error_code error;
    std::filesystem::remove_all(DriversFolder() / folder, error);
}
#endif

} // namespace Gr2Port
