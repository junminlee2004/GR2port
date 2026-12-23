// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Where the game's particle curves are in the curve texture, 2048 texels wide and 1024 high: a
// curve's low 11 bits pick its column, the rest its block of 64 rows.

// The texture's u at a column.
float CurveU(uint column) {
    return clamp((1.0 / 2048.0) * float(column) + (1.0 / 4096.0), 0.0, 1.0);
}

// The texture's v at x from 0 to 1 along the block that starts at first_row.
float CurveV(float first_row, float x) {
    const float row = clamp(max(0.0, x), 0.0, 1.0) * 63.0 + first_row;
    return clamp((1.0 / 1024.0) * row + (1.0 / 2048.0), 0.0, 1.0);
}
