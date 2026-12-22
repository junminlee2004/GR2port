// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <utility>
#include <vector>

#include "graphics/gr2port/device.h"
#include "graphics/gr2port/window_turn.h"

namespace Gr2Port {

/// The window's swapchain: immediate presentation without VSync where the surface has it, else
/// FIFO. Each image has its own semaphore for the end of the frame drawn into it.
class Swapchain {
public:
    explicit Swapchain(const Device& device) : d{device} {}

    /// Creates the swapchain at the window's size, replacing the current one. The device must
    /// be idle.
    bool Create(u32 width, u32 height);

    /// With the device idle: frees the swapchain, before its surface is made again. Create makes
    /// the next one.
    void Release();

    /// Acquires the next image, signalling acquired; false when the swapchain needs creating.
    bool Acquire(vk::Semaphore acquired, u32& index);

    /// Presents image index after its rendered semaphore, with present id where it is not 0;
    /// false when the swapchain needs creating.
    bool Present(u32 index, u64 id = 0);

    /// The thread of the paced presents: presents as Present does, through the device's present
    /// queue. Where the presents are timed, an image with a show_at shows no sooner than then.
    bool PresentPaced(u32 index, u64 id = 0, std::chrono::steady_clock::time_point show_at = {});

    /// The thread of the paced presents, where the presents are timed: when an image handed over
    /// at handed and to show as soon as it can would show, by the times the last ones showed.
    std::chrono::steady_clock::time_point NextShown(std::chrono::steady_clock::time_point handed);

    /// If hdr is true, Create makes an HDR10 swapchain where the surface offers one, whose
    /// metadata tell the display's peak and the picture's paper white.
    void SetHdr(bool hdr, float peak_nits, float paper_white_nits) {
        hdr_wanted = hdr;
        hdr_peak_nits = peak_nits;
        hdr_paper_white_nits = paper_white_nits;
    }

    /// If turns is true, Create makes images that lie as the display's panel does (WindowTurn),
    /// which the display then shows without turning them; otherwise they stay upright.
    void SetTurns(bool turns) {
        turns_wanted = turns;
    }

    /// If two is true, Create makes room for two images acquired at once, as frame generation's
    /// two presents a frame take.
    void SetTwoAcquired(bool two) {
        two_wanted = two;
    }

    /// Two images can be acquired at once.
    bool TakesTwo() const {
        return takes_two;
    }

    /// Frame generation's presents go through the device's present queue on a thread of their own
    /// (PresentPaced), while the next frame acquires its images: where there is a present queue and
    /// room for the images of two frames acquired at once, without VSync or with timed presents
    /// (Timed). With VSync and untimed, a screen of more than twice the frame rate would show the
    /// second image a refresh after the first where the GPU makes both later than half a frame.
    bool Paced() const {
        return paced;
    }

    /// Without VSync: each image shows as soon as it is presented.
    bool Immediate() const {
        return immediate;
    }

    /// Paced with VSync, the presents carry the time they are to show at (Device::display_timing):
    /// the thread of the paced presents hands over a frame's two images at once, the second with
    /// its time, so that the next frame need not wait for its images.
    bool Timed() const {
        return timed;
    }

    /// Where the presents are timed: the screen's refresh period.
    std::chrono::nanoseconds Refresh() const {
        return refresh;
    }

    /// The images take HDR10: ST 2084 of BT.2020 light.
    bool Hdr() const {
        return hdr;
    }

    vk::Format Format() const {
        return format;
    }
    /// The window's size, upright: its images are ImageExtent.
    vk::Extent2D Extent() const {
        return extent;
    }
    /// How the images are turned from the window's picture.
    Turn WindowTurn() const {
        return turn;
    }
    vk::Extent2D ImageExtent() const {
        return Turned(turn, extent);
    }
    vk::Image Image(u32 index) const {
        return images[index];
    }
    vk::ImageView View(u32 index) const {
        return views[index];
    }
    vk::Semaphore Rendered(u32 index) const {
        return rendered[index];
    }

private:
    void Destroy();
    bool PresentOn(vk::Queue queue, u32 index, u64 id,
                   std::chrono::steady_clock::time_point show_at = {});

    const Device& d;
    // Acquires and presents, which may come from two threads, take the swapchain in turn; a paced
    // present signals presented.
    std::mutex mutex;
    std::condition_variable presented;
    bool paced = false;
    vk::SwapchainKHR swapchain;
    vk::Format format = vk::Format::eUndefined;
    bool hdr_wanted = false;
    float hdr_peak_nits = 0.0f;
    float hdr_paper_white_nits = 0.0f;
    bool hdr = false;
    bool turns_wanted = false;
    Turn turn = Turn::None;
    bool two_wanted = false;
    bool takes_two = false;
    bool immediate = false;
    bool timed = false;
    std::chrono::nanoseconds refresh{};
    // Timed: the last present's id, the ids of the last presents to show as soon as they could
    // with the times they were handed over, the times from their handing over to their showing,
    // the next of these to replace, and the last time an image showed.
    u32 timing_id = 0;
    std::array<std::pair<u32, std::chrono::nanoseconds>, 16> handed{};
    std::array<std::chrono::nanoseconds, 32> leads{};
    u32 next_lead = 0;
    std::chrono::nanoseconds last_shown{};
    vk::Extent2D extent;
    std::vector<vk::Image> images;
    std::vector<vk::ImageView> views;
    std::vector<vk::Semaphore> rendered;
};

} // namespace Gr2Port
