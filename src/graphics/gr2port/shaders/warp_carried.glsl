// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Motion Warp carries the Character list and the ink lines drawn around it on by the list's motion,
// and the world by its own. An image of the scene's size tells them apart, a pixel of the frame at
// a time: frame_generation_behind.comp sets CarriedList where the frame shows the list and nothing
// elsewhere, in the squares it copies, which hold every place the warp asks about, and the
// outlines' pixel program then adds CarriedLine where it draws a line and CarriedInk where the line
// is at least half as strong as at its centre (contour.frag with CARRIED).

#ifndef WARP_CARRIED_GLSL
#define WARP_CARRIED_GLSL

const uint CarriedList = 1u;
const uint CarriedInk = 2u;
const uint CarriedLine = 4u;
// Any of the list and its lines.
const uint CarriedHeld = CarriedList | CarriedInk | CarriedLine;
// frame_generation_smear.comp then adds, in a frame the game's motion blur draws over, to the
// pixels that hold none of the list or its lines: CarriedBeside where a pixel a step or two away
// holds some, and CarriedBlurred where the blur spread some into the pixel. Between its passes it
// keeps CarriedAround in the first pixel of a square of pixels that holds one to mark, which
// tells nothing of that pixel.
const uint CarriedBeside = 8u;
const uint CarriedBlurred = 16u;
const uint CarriedAround = 32u;

// frame_generation_marks.comp then tells the same of each pixel of the picture, which is made of
// several of the frame's: in MarkGoes how much of it goes on with the list, the list and the ink
// of its lines, from 0 to MarkGoes; MarkHeld where it holds any of the list or its lines,
// MarkAllList where it is all the list's own, MarkInked where it holds a line's ink, and
// MarkBlurred where the motion blur spread the list or a line into one of the pixels it is made
// of.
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
