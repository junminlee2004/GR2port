// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <chrono>

#include "common/logging/log.h"
#include "graphics/gr2port/device_lost.h"
#include "graphics/gr2port/low_latency.h"
#include "graphics/gr2port/settings.h"
#include "graphics/gr2port/swapchain.h"
#include "graphics/gr2port/vblank.h"

namespace Gr2Port {

namespace {

vk::SurfaceFormatKHR PickFormat(const std::vector<vk::SurfaceFormatKHR>& formats, bool hdr) {
    if (hdr) {
        for (const vk::SurfaceFormatKHR& f : formats) {
            if ((f.format == vk::Format::eA2B10G10R10UnormPack32 ||
                 f.format == vk::Format::eA2R10G10B10UnormPack32) &&
                f.colorSpace == vk::ColorSpaceKHR::eHdr10St2084EXT) {
                return f;
            }
        }
        LOG_WARNING(Render_Vulkan, "GR2port: the window takes no HDR10, so it shows SDR");
    }
    for (const vk::SurfaceFormatKHR& f : formats) {
        if ((f.format == vk::Format::eB8G8R8A8Unorm || f.format == vk::Format::eR8G8B8A8Unorm) &&
            f.colorSpace == vk::ColorSpaceKHR::eSrgbNonlinear) {
            return f;
        }
    }
    return formats.front();
}

// Without VSync frames show at once where the surface allows it. Double and triple buffering
// queue frames for the display (FIFO), the one mode every device has.
vk::PresentModeKHR PickMode(const std::vector<vk::PresentModeKHR>& modes, Settings::VSync vsync) {
    if (vsync == Settings::VSync::Off &&
        std::ranges::find(modes, vk::PresentModeKHR::eImmediate) != modes.end()) {
        return vk::PresentModeKHR::eImmediate;
    }
    return vk::PresentModeKHR::eFifo;
}

} // namespace

bool Swapchain::Create(u32 width, u32 height) {
    const auto& dl = d.dispatch;
    const auto [caps_result, caps] = d.gpu.getSurfaceCapabilitiesKHR(d.surface, dl);
    const auto [formats_result, formats] = d.gpu.getSurfaceFormatsKHR(d.surface, dl);
    const auto [modes_result, modes] = d.gpu.getSurfacePresentModesKHR(d.surface, dl);
    if (caps_result != vk::Result::eSuccess || formats_result != vk::Result::eSuccess ||
        modes_result != vk::Result::eSuccess || formats.empty()) {
        LOG_ERROR(Render_Vulkan, "GR2port: no surface properties");
        return false;
    }
    extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        extent.width = std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (extent.width == 0 || extent.height == 0) {
        return false;
    }
    turn = turns_wanted ? TurnOf(caps) : Turn::None;
    const vk::SurfaceFormatKHR surface_format = PickFormat(formats, hdr_wanted);
    // Double and triple buffering keep two and three images where the surface allows that many;
    // without VSync the swapchain takes one more than the surface's least.
    const Settings::VSync vsync = Settings::Get().display.vsync;
    u32 image_count = caps.minImageCount + 1;
    if (vsync == Settings::VSync::DoubleBuffered) {
        image_count = std::max(caps.minImageCount, 2u);
    } else if (vsync == Settings::VSync::TripleBuffered) {
        image_count = std::max(caps.minImageCount, 3u);
    }
    // An application may hold as many images at once as the swapchain has beyond the least. Paced,
    // a frame's two images may wait for their presents while the next frame acquires its two.
    const vk::PresentModeKHR mode = PickMode(modes, vsync);
    const bool pace = two_wanted && d.present_queue &&
                      (mode == vk::PresentModeKHR::eImmediate || d.display_timing);
    if (two_wanted) {
        image_count = std::max(image_count, caps.minImageCount + (pace ? 4 : 2));
    }
    // The present queue's family, where it is another, shares the images.
    const std::array families{d.queue_family, d.present_family};
    const bool shared = pace && d.present_family != d.queue_family;
    if (caps.maxImageCount != 0) {
        image_count = std::min(image_count, caps.maxImageCount);
    }
    const vk::SwapchainKHR old = swapchain;
    // Reflex's markers and sleep name a swapchain made for them.
    LowLatency::SwapchainGone();
    vk::SwapchainLatencyCreateInfoNV latency{.latencyModeEnable = true};
    const vk::SwapchainCreateInfoKHR info{
        .pNext = LowLatency::ReflexSwapchain() ? &latency : nullptr,
        .surface = d.surface,
        .minImageCount = image_count,
        .imageFormat = surface_format.format,
        .imageColorSpace = surface_format.colorSpace,
        .imageExtent = ImageExtent(),
        .imageArrayLayers = 1,
        .imageUsage = vk::ImageUsageFlagBits::eColorAttachment |
                      vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc,
        .imageSharingMode = shared ? vk::SharingMode::eConcurrent : vk::SharingMode::eExclusive,
        .queueFamilyIndexCount = shared ? 2u : 0u,
        .pQueueFamilyIndices = shared ? families.data() : nullptr,
        // An upright image is turned to the panel by the presentation engine: on a phone whose
        // landscape window sits on a portrait panel that may take the GPU, every frame.
        .preTransform = turn == Turn::None && caps.supportedTransforms &
                                                  vk::SurfaceTransformFlagBitsKHR::eIdentity
                            ? vk::SurfaceTransformFlagBitsKHR::eIdentity
                            : caps.currentTransform,
        .compositeAlpha = vk::CompositeAlphaFlagBitsKHR::eOpaque,
        .presentMode = mode,
        .clipped = true,
        .oldSwapchain = old,
    };
    const auto [result, created] = d.device.createSwapchainKHR(info, nullptr, dl);
    Destroy();
    if (old) {
        d.device.destroySwapchainKHR(old, nullptr, dl);
    }
    swapchain = nullptr;
    if (result != vk::Result::eSuccess) {
        LOG_ERROR(Render_Vulkan, "GR2port: no swapchain: {}", vk::to_string(result));
        return false;
    }
    swapchain = created;
    LowLatency::SwapchainMade(swapchain);
    format = surface_format.format;
    hdr = surface_format.colorSpace == vk::ColorSpaceKHR::eHdr10St2084EXT;
    immediate = info.presentMode == vk::PresentModeKHR::eImmediate;
    if (hdr && d.hdr_metadata) {
        const vk::HdrMetadataEXT metadata{
            .displayPrimaryRed = {0.708f, 0.292f},
            .displayPrimaryGreen = {0.170f, 0.797f},
            .displayPrimaryBlue = {0.131f, 0.046f},
            .whitePoint = {0.3127f, 0.3290f},
            .maxLuminance = hdr_peak_nits,
            .maxContentLightLevel = hdr_peak_nits,
            .maxFrameAverageLightLevel = hdr_paper_white_nits,
        };
        d.device.setHdrMetadataEXT(swapchain, metadata, dl);
    }
    images = d.device.getSwapchainImagesKHR(swapchain, dl).value;
    takes_two = two_wanted && images.size() >= caps.minImageCount + 2;
    paced = pace && images.size() >= caps.minImageCount + 4;
    timed = paced && !immediate;
    refresh = {};
    handed = {};
    leads = {};
    last_shown = {};
    for (const vk::Image image : images) {
        const vk::ImageViewCreateInfo view_info{
            .image = image,
            .viewType = vk::ImageViewType::e2D,
            .format = format,
            .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
        };
        views.push_back(d.device.createImageView(view_info, nullptr, dl).value);
        rendered.push_back(d.device.createSemaphore({}, nullptr, dl).value);
    }
    LOG_INFO(Render_Vulkan, "GR2port: swapchain {}x{}{}, {} images, {}, {}{}", extent.width,
             extent.height, turn != Turn::None ? " turned to the panel" : "", images.size(),
             vk::to_string(info.presentMode), hdr ? "HDR10" : "SDR",
             paced ? (timed ? ", paced timed presents" : ", paced presents") : "");
    Vblank::SetSynced(info.presentMode != vk::PresentModeKHR::eImmediate);
    return true;
}

void Swapchain::Release() {
    Destroy();
    if (swapchain) {
        LowLatency::SwapchainGone();
        d.device.destroySwapchainKHR(swapchain, nullptr, d.dispatch);
        swapchain = nullptr;
    }
}

void Swapchain::Destroy() {
    const auto& dl = d.dispatch;
    for (const vk::ImageView view : views) {
        d.device.destroyImageView(view, nullptr, dl);
    }
    for (const vk::Semaphore semaphore : rendered) {
        d.device.destroySemaphore(semaphore, nullptr, dl);
    }
    views.clear();
    rendered.clear();
    images.clear();
}

bool Swapchain::Acquire(vk::Semaphore acquired, u32& index) {
    if (!swapchain) {
        return false;
    }
    std::unique_lock lock{mutex};
    // Paced, the image may come only after the other thread's next present, which the wait for it
    // lets in.
    vk::ResultValue<u32> next = d.device.acquireNextImageKHR(swapchain, paced ? 0 : UINT64_MAX,
                                                             acquired, nullptr, d.dispatch);
    while (paced && (next.result == vk::Result::eNotReady || next.result == vk::Result::eTimeout)) {
        presented.wait_for(lock, std::chrono::milliseconds{1});
        next = d.device.acquireNextImageKHR(swapchain, 0, acquired, nullptr, d.dispatch);
    }
    DeviceLost::Check(d, next.result, "the swapchain's next image");
    if (next.result != vk::Result::eSuccess && next.result != vk::Result::eSuboptimalKHR) {
        return false;
    }
    index = next.value;
    return true;
}

bool Swapchain::Present(u32 index, u64 id) {
    std::scoped_lock lock{mutex};
    return PresentOn(d.queue, index, id);
}

bool Swapchain::PresentPaced(u32 index, u64 id, std::chrono::steady_clock::time_point show_at) {
    bool current = false;
    {
        std::scoped_lock lock{mutex};
        current = PresentOn(d.present_queue, index, id, show_at);
    }
    presented.notify_one();
    return current;
}

std::chrono::steady_clock::time_point Swapchain::NextShown(
    std::chrono::steady_clock::time_point handed_at) {
    using std::chrono::nanoseconds;
    std::scoped_lock lock{mutex};
    const auto& dl = d.dispatch;
    const auto [cycle_result, cycle] = d.device.getRefreshCycleDurationGOOGLE(swapchain, dl);
    if (cycle_result == vk::Result::eSuccess && cycle.refreshDuration != 0) {
        refresh = nanoseconds{cycle.refreshDuration};
    }
    // An image handed over to show as soon as it can shows at the first refresh at least the
    // shortest of these times after its handing over.
    const auto [timings_result, timings] = d.device.getPastPresentationTimingGOOGLE(swapchain, dl);
    if (timings_result == vk::Result::eSuccess) {
        for (const vk::PastPresentationTimingGOOGLE& timing : timings) {
            const nanoseconds shown{timing.actualPresentTime};
            last_shown = std::max(last_shown, shown);
            auto& [handed_id, handed_time] = handed[timing.presentID % handed.size()];
            if (handed_id == timing.presentID && shown > handed_time) {
                leads[next_lead++ % leads.size()] = shown - handed_time;
                handed_id = 0;
            }
        }
    }
    nanoseconds lead = refresh;
    if (next_lead != 0) {
        lead = *std::min_element(leads.begin(),
                                 leads.begin() + std::min<size_t>(next_lead, leads.size()));
    }
    nanoseconds shown = handed_at.time_since_epoch() + lead;
    if (last_shown.count() != 0 && refresh.count() != 0 && shown > last_shown) {
        const auto refreshes = (shown - last_shown + refresh - nanoseconds{1}) / refresh;
        shown = last_shown + refreshes * refresh;
    }
    return std::chrono::steady_clock::time_point{
        std::chrono::duration_cast<std::chrono::steady_clock::duration>(shown)};
}

bool Swapchain::PresentOn(vk::Queue queue, u32 index, u64 id,
                          std::chrono::steady_clock::time_point show_at) {
    const vk::PresentIdKHR present_id{.swapchainCount = 1, .pPresentIds = &id};
    // Timed, each present carries an id that the times it showed come back with, and a time to
    // show at where it has one; 0 shows it as soon as it can.
    const std::chrono::nanoseconds at = show_at.time_since_epoch();
    const vk::PresentTimeGOOGLE time{.presentID = ++timing_id,
                                     .desiredPresentTime = static_cast<u64>(at.count())};
    const vk::PresentTimesInfoGOOGLE times{
        .pNext = id != 0 ? &present_id : nullptr,
        .swapchainCount = 1,
        .pTimes = &time,
    };
    if (timed && at.count() == 0) {
        handed[timing_id % handed.size()] = {timing_id,
                                             std::chrono::steady_clock::now().time_since_epoch()};
    }
    const vk::PresentInfoKHR info{
        .pNext = timed ? static_cast<const void*>(&times)
                       : (id != 0 ? static_cast<const void*>(&present_id) : nullptr),
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &rendered[index],
        .swapchainCount = 1,
        .pSwapchains = &swapchain,
        .pImageIndices = &index,
    };
    const vk::Result result = queue.presentKHR(info, d.dispatch);
    DeviceLost::Check(d, result, "the present");
#ifdef __ANDROID__
    // Android answers every present that its presentation engine turns to the panel with
    // suboptimal, and the swapchain still serves.
    return result == vk::Result::eSuccess || result == vk::Result::eSuboptimalKHR;
#else
    return result == vk::Result::eSuccess;
#endif
}

} // namespace Gr2Port
