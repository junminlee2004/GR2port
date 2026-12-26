#!/bin/bash
# SPDX-FileCopyrightText: Copyright 2026 GR2port
# SPDX-License-Identifier: GPL-2.0-or-later

# Copies recompiled mode's generator, at the places it has in the tree, for the macOS app and the
# arm64 Linux AppImage. digest.txt is its hash: libraries of another generator are made again.
# Usage: recompiler-tree.sh DESTINATION [TOOLCHAIN]
# TOOLCHAIN: a folder that the tree carries as toolchain (the AppImage's compiler and programs).

set -e

source="$(cd "$(dirname "$0")/../../.." && pwd)"
recompiler="${1:?the folder that receives the generator}"
toolchain="$2"
zydis="$source/externals/zydis-4.1"
mkdir -p "$recompiler/src/core/recompiled" "$recompiler/third_party" \
	"$recompiler/externals/zydis-4.1/dependencies/zycore"
cp "$source/src/core/recompiled/build-library.py" "$recompiler/src/core/recompiled/"
cp -R "$source/src/core/recompiled/inputs" "$recompiler/src/core/recompiled/"
cp -R "$source/third_party/recompiler" "$source/third_party/cpu-runtime" "$recompiler/third_party/"
cp -R "$zydis/LICENSE" "$zydis/include" "$zydis/src" "$recompiler/externals/zydis-4.1/"
cp -R "$zydis/dependencies/zycore/LICENSE" "$zydis/dependencies/zycore/include" \
	"$zydis/dependencies/zycore/src" "$recompiler/externals/zydis-4.1/dependencies/zycore/"
if [ -n "$toolchain" ]; then
	cp -R "$toolchain" "$recompiler/toolchain"
fi
(cd "$recompiler" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 shasum -a 256 |
	shasum -a 256 | cut -d ' ' -f 1) >"$recompiler/digest.txt"
