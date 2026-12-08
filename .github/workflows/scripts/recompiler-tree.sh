#!/bin/bash
# SPDX-FileCopyrightText: Copyright 2026 GR2port
# SPDX-License-Identifier: GPL-2.0-or-later

# The generator that makes recompiled mode's libraries from the player's game on the first start,
# at the places it has in the tree, and digest.txt, a hash of all of it: libraries that another
# generator made are made again. The macOS app and the arm64 Linux AppImage carry it.
# Usage: recompiler-tree.sh DESTINATION

set -e

source="$(cd "$(dirname "$0")/../../.." && pwd)"
recompiler="${1:?the folder that receives the generator}"
zydis="$source/externals/zydis-4.1"
mkdir -p "$recompiler/src/core/recompiled" "$recompiler/third_party" \
	"$recompiler/externals/zydis-4.1/dependencies/zycore"
cp "$source/src/core/recompiled/build-library.py" "$recompiler/src/core/recompiled/"
cp -R "$source/src/core/recompiled/inputs" "$recompiler/src/core/recompiled/"
cp -R "$source/third_party/recompiler" "$source/third_party/cpu-runtime" "$recompiler/third_party/"
cp -R "$zydis/LICENSE" "$zydis/include" "$zydis/src" "$recompiler/externals/zydis-4.1/"
cp -R "$zydis/dependencies/zycore/LICENSE" "$zydis/dependencies/zycore/include" \
	"$zydis/dependencies/zycore/src" "$recompiler/externals/zydis-4.1/dependencies/zycore/"
(cd "$recompiler" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 shasum -a 256 |
	shasum -a 256 | cut -d ' ' -f 1) >"$recompiler/digest.txt"
