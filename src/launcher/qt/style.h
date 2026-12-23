// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

class QStyle;

namespace Gr2Port::Launcher {

/// A tab bar's property: the pixels each tab gives up from the space around its name.
inline constexpr char TabSpaceTaken[] = "tabSpaceTaken";

/// Qt's Fusion with the check boxes, group boxes and tab widths of the Windows launcher, which the
/// dialogs' fixed places are measured for. The caller owns it.
QStyle* MakeStyle();

} // namespace Gr2Port::Launcher
