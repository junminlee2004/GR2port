// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"

// Gravity Rush 2's renderer and the hooks on its executable.
namespace Gr2Port {

/// Installs the hooks when module_base is the Gravity Rush 2 executable.
void Install(VAddr module_base);

/// Waits for the pipelines the renderer builds at start. Returns at once when it is not started.
void WaitForPipelines();

} // namespace Gr2Port
