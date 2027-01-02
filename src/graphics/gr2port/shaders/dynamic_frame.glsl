// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Whether Dynamic Resolution can draw a frame smaller than the scene's images, 0 or 1; pipeline.cpp
// sets it. At 0 the programs hold none of the limits that keep a read inside the frame.
#ifndef DYNAMIC_FRAME_GLSL
#define DYNAMIC_FRAME_GLSL
layout(constant_id = 101) const uint DynamicFrame = 1u;
#endif
