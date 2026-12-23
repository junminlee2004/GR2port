// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The texture array's slot count, a power of two, less one; pipeline.cpp sets it for the GPU. The
// mask keeps every read inside the array, whose slots all hold a texture (white until one is
// installed).
#ifndef TEXTURE_SLOTS
#define TEXTURE_SLOTS
layout(constant_id = 100) const uint TextureSlotMask = 0xffffu;
#endif
