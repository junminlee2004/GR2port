// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// F16 marks what a program made with F16_VALUES keeps as 16-bit floats: colours, alphas, normals
// and shares. Places, depths and distances stay whole.

#ifndef F16_GLSL
#define F16_GLSL

#ifdef F16_VALUES
#define F16 mediump
#else
#define F16
#endif

#endif
