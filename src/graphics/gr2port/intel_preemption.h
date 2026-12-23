// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "graphics/gr2port/device.h"

// Intel's Windows driver lets Windows preempt work inside a draw on Gen11 GPUs, and resumes a
// submit of more than about 12 shader programs wrongly: the device is lost. It is not with
// EnablePreemption = 0 under the GPU scheduler's registry key, from Windows' next start.
namespace Gr2Port::IntelPreemption {

/// Render thread, after the device is lost: on an Intel Gen11 GPU under Intel's Windows driver with
/// Windows' GPU preemption on, asks once a run whether to turn it off. Yes sets EnablePreemption to
/// 0 with an administrator's consent and restarts Windows.
void OfferToTurnOff(const Device& device);

} // namespace Gr2Port::IntelPreemption
