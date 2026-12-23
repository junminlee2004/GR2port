// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// What goes on with the Character list in Motion Warp, for each pixel of the frame: CarriedList
// where the list shows (frame_generation_behind.comp), CarriedLine where an outline draws and
// CarriedInk where the line is at least half as strong as at its centre (contour.frag).

#ifndef WARP_CARRIED_GLSL
#define WARP_CARRIED_GLSL

const uint CarriedList = 1u;
const uint CarriedInk = 2u;
const uint CarriedLine = 4u;
// Any of the list and its lines.
const uint CarriedHeld = CarriedList | CarriedInk | CarriedLine;
// frame_generation_smear.comp's, in pixels without the list: CarriedBeside where a pixel a step or
// two away holds some, CarriedBlurred where the motion blur spread some in. CarriedAround, in the
// first pixel of a square that holds one to mark, tells nothing of that pixel.
const uint CarriedBeside = 8u;
const uint CarriedBlurred = 16u;
const uint CarriedAround = 32u;

// frame_generation_marks.comp's marks of a pixel of the picture: in MarkGoes the share of it that
// goes on with the list and the ink; whether it holds any of the list or its lines, the list alone,
// a line's ink, or, in a pixel of the frame it is made of, what the motion blur spread of them.
const uint MarkGoes = 255u;
const uint MarkHeld = 256u;
const uint MarkAllList = 512u;
const uint MarkInked = 1024u;
const uint MarkBlurred = 2048u;
// A pixel of the picture holds nothing of the Character list or its lines where they are less than
// this share of it: less than a step of its 8 bits.
const float MarkLeast = 1.0 / 256.0;
// The share of a pixel that is all of it but for rounding.
const float AllCarried = 0.999;

#endif
