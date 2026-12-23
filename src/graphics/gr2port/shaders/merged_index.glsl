// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// MergedDraws draws each list in merged runs whose records share a window of 65536. A run's
// indices hold their draw's record less the window's first, its base instance, in the upper 16 bits
// and the vertex in the lower.
#define VERTEX_INDEX (uint(gl_VertexIndex) & 0xffffu)
#define DRAW_RECORD (uint(gl_BaseInstance) + (uint(gl_VertexIndex) >> 16))
