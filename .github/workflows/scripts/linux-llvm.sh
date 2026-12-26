#!/bin/sh
# SPDX-FileCopyrightText: Copyright 2026 GR2port
# SPDX-License-Identifier: GPL-2.0-or-later

# Builds clang and lld as one arm64 Linux program (only the AArch64 target, with the C++ library
# linked in) on an arm64 Linux machine: the compiler of recompiled mode's generator in the arm64
# AppImage (linux-appimage-sdl.sh's LINUX_LLVM), so that a system needs no compiler of its own.
#   linux-llvm.sh SRC BUILD
# SRC: an extracted llvm-project release (llvm, clang, lld, cmake, third-party, libc and
# libunwind/include). BUILD: receives bin/llvm, lib/clang/N/include and LLVM's license.
set -e
SRC=$1
BUILD=$2
[ -f "$SRC/llvm/CMakeLists.txt" ] && [ -n "$BUILD" ] || { echo "usage: $0 SRC BUILD" >&2; exit 1; }
# The other programs that LLVM can put in the one: none of them is used.
OFF=
for tool in LLVM_LIPO LLVM_DEBUGINFOD LLVM_SYMBOLIZER LLVM_OBJDUMP LLVM_DEBUGINFOD_FIND LLVM_RC \
    LLVM_READTAPI LLVM_DWP LLVM_CGDATA LLVM_NM LLVM_ML LLVM_AR LLVM_SIZE DSYMUTIL LLVM_READOBJ \
    LLVM_LIBTOOL_DARWIN LLVM_CXXFILT LLVM_IFS SANCOV LLVM_OBJCOPY LLVM_GSYMUTIL LLVM_MT; do
    OFF="$OFF -DLLVM_TOOL_${tool}_BUILD=OFF"
done
# The program needs only the C library: no zlib, zstd, libxml2 or libedit, which the build
# machine has and a system may not. LLVM_APPEND_VC_REV: LLVM would put the commit of a checkout
# around SRC in its version, and the same compiler would differ from one build to the next.
# shellcheck disable=SC2086
cmake -G Ninja -S "$SRC/llvm" -B "$BUILD" \
    -DCMAKE_BUILD_TYPE=Release \
    -DLLVM_ENABLE_PROJECTS="clang;lld" -DLLVM_TARGETS_TO_BUILD=AArch64 \
    -DLLVM_STATIC_LINK_CXX_STDLIB=ON \
    -DLLVM_TOOL_LLVM_DRIVER_BUILD=ON $OFF -DLLVM_APPEND_VC_REV=OFF \
    -DCLANG_TOOL_CLANG_SCAN_DEPS_BUILD=OFF -DCLANG_TOOL_CLANG_INSTALLAPI_BUILD=OFF \
    -DCLANG_ENABLE_STATIC_ANALYZER=OFF -DCLANG_PLUGIN_SUPPORT=OFF \
    -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF \
    -DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_ENABLE_LIBPFM=OFF -DLLVM_ENABLE_BINDINGS=OFF \
    -DLLVM_ENABLE_PLUGINS=OFF \
    -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF \
    -DLLVM_INCLUDE_DOCS=OFF -DCLANG_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_DOCS=OFF
cmake --build "$BUILD" --target llvm-driver clang-resource-headers
cp "$SRC/llvm/LICENSE.TXT" "$BUILD/LICENSE-llvm.txt"
