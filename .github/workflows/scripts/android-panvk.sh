#!/bin/sh
# SPDX-FileCopyrightText: Copyright 2026 GR2port
# SPDX-License-Identifier: GPL-2.0-or-later

# PanVK for Mali GPUs on Arm's kernel driver (kbase), JimVulkan's port of Mesa's Vulkan driver for
# Mali, which the app loads in place of the device's own (android-apk.sh's ANDROID_PANVK): the
# driver alone, built with the NDK for arm64 as the project's own build.sh builds it, but for
# Android 11 (API 30), the app's oldest, where the project builds for Android 12. Below Android 12
# the project's build leaves out its libui gralloc backend, which a driver that libadrenotools
# loads cannot reach anyway, and describes the window's buffers by reading Arm's and MediaTek's
# buffer handles, as it does there.
#   android-panvk.sh SRC BUILD
# SRC: the project's source at the commit below; BUILD: the build's folder, which receives
# libvulkan_panfrost.so and the project's notices beside it.
# ANDROID_NDK_HOME names the NDK. The build runs on Linux, as the project's: Meson, which fetches
# libdrm, zlib and Expat, Ninja, glslangValidator, pkg-config and Python with the mako, packaging
# and yaml modules, and for the host tools LLVM, clang, libclc and the SPIR-V LLVM translator of
# one major version, whose llvm-config LLVM_CONFIG names (default llvm-config).
#   mali-panvk: f43437501d8cd8c0733327adaf87d818d86ce64b (r11, Mesa 27.0.0-devel)
#   https://github.com/JimVulkan/mali-panvk
set -e
SRC=$1
BUILD=$2
[ -f "$SRC/build.sh" ] && [ -f "$SRC/src/panfrost/vulkan/panvk_android.c" ] && [ -n "$BUILD" ] ||
    { echo "usage: $0 SRC BUILD" >&2; exit 1; }
[ -n "$ANDROID_NDK_HOME" ] || { echo "$0: ANDROID_NDK_HOME does not name the NDK" >&2; exit 1; }
mkdir -p "$BUILD"
BUILD=$(cd "$BUILD" && pwd)
BIN=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin

# The host tools compile the driver's OpenCL helper kernels while it builds, so they come from the
# same source.
cat > "$BUILD/native.ini" <<EOF
[binaries]
llvm-config = '${LLVM_CONFIG:-llvm-config}'
EOF
meson setup "$BUILD/host" "$SRC" --native-file "$BUILD/native.ini" \
    -Dbuildtype=debugoptimized -Dmesa-clc=enabled -Dprecomp-compiler=enabled \
    -Dvulkan-drivers=panfrost -Dgallium-drivers= -Dplatforms= -Dllvm=enabled \
    -Dgles1=disabled -Dgles2=disabled -Degl=disabled -Dglx=disabled -Dgbm=disabled \
    -Dtools= -Dvideo-codecs= \
    -Dallow-fallback-for=libdrm --force-fallback-for=libdrm,expat,zlib \
    -Dlibdrm:default_library=static
ninja -C "$BUILD/host" src/compiler/clc/mesa_clc src/compiler/spirv/vtn_bindgen2 \
    src/panfrost/clc/panfrost_compile
mkdir -p "$BUILD/host/bin"
cp "$BUILD/host/src/compiler/clc/mesa_clc" "$BUILD/host/src/compiler/spirv/vtn_bindgen2" \
    "$BUILD/host/src/panfrost/clc/panfrost_compile" "$BUILD/host/bin/"
PATH=$BUILD/host/bin:$PATH
export PATH

# The driver, with the project's options but Android 11's compiler and platform level.
mkdir -p "$BUILD/pkgconfig-empty"
cat > "$BUILD/cross.ini" <<EOF
[binaries]
c = '$BIN/aarch64-linux-android30-clang'
cpp = '$BIN/aarch64-linux-android30-clang++'
ar = '$BIN/llvm-ar'
strip = '$BIN/llvm-strip'
pkg-config = 'pkg-config'

[properties]
pkg_config_libdir = ['$BUILD/pkgconfig-empty']
cpp_link_args = ['-static-libstdc++']

[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
EOF
meson setup "$BUILD/android" "$SRC" --cross-file "$BUILD/cross.ini" \
    -Dbuildtype=debugoptimized -Db_ndebug=true \
    -Dplatforms=android -Dplatform-sdk-version=30 -Dandroid-stub=true -Dandroid-strict=false \
    -Dandroid-libbacktrace=disabled \
    -Dvulkan-drivers=panfrost -Dgallium-drivers= -Dvulkan-layers= -Dtools= -Dvideo-codecs= \
    -Dmesa-clc=system -Dprecomp-compiler=system \
    -Dllvm=disabled -Dzstd=disabled -Dlmsensors=disabled -Dperfetto=false \
    -Dglx=disabled -Dgbm=disabled -Degl=disabled -Dgles1=disabled -Dgles2=disabled \
    -Dallow-fallback-for=libdrm,perfetto --force-fallback-for=expat,libdrm,zlib \
    -Dlibdrm:default_library=static -Dexpat:default_library=static -Dzlib:default_library=static
ninja -C "$BUILD/android" src/panfrost/vulkan/libvulkan_panfrost.so
"$BIN/llvm-strip" -o "$BUILD/libvulkan_panfrost.so" \
    "$BUILD/android/src/panfrost/vulkan/libvulkan_panfrost.so"
cp "$SRC/android/NOTICE.txt" "$BUILD/NOTICE-panvk.txt"
