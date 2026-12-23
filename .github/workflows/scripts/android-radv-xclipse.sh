#!/bin/sh
# SPDX-FileCopyrightText: Copyright 2026 GR2port
# SPDX-License-Identifier: GPL-2.0-or-later

# Builds RADV for the Xclipse GPUs of Samsung's Exynos devices, a port of Mesa's AMD driver, for the
# app to load in place of the device's own (android-apk.sh's ANDROID_RADV). The project's build.sh
# builds it for Android 14, the oldest it runs on.
#   android-radv-xclipse.sh SRC BUILD
# SRC: the project's source at the commit below. BUILD: receives libvulkan_radeon.so and the
# project's notices. ANDROID_NDK_HOME names the NDK. Needs Meson (which fetches libdrm, zlib and
# Expat), Ninja, glslangValidator and Python with mako and packaging.
#   RADV for Samsung Xclipse: cc87fdf71267dd0acc3b470920a6566a1a46f0be (1.9.0, Mesa 27.0.0-devel)
#   https://github.com/JimVulkan/radv-xclipse
set -e
SRC=$1
BUILD=$2
[ -f "$SRC/build.sh" ] && [ -f "$SRC/src/amd/vulkan/radv_physical_device.c" ] && [ -n "$BUILD" ] ||
    { echo "usage: $0 SRC BUILD" >&2; exit 1; }
[ -n "$ANDROID_NDK_HOME" ] || { echo "$0: ANDROID_NDK_HOME does not name the NDK" >&2; exit 1; }
mkdir -p "$BUILD"
BUILD=$(cd "$BUILD" && pwd)
# build.sh leaves the stripped driver as vulkan.radeon.so. An app's native libraries are lib*.so.
BUILD_DIR=$BUILD sh "$SRC/build.sh" "$ANDROID_NDK_HOME"
cp "$BUILD/vulkan.radeon.so" "$BUILD/libvulkan_radeon.so"
cp "$SRC/android/NOTICE.txt" "$BUILD/NOTICE-radv-xclipse.txt"
