# SPDX-FileCopyrightText: 2024 shadPS4 Emulator Project
# SPDX-FileCopyrightText: Copyright 2026 GR2port
# SPDX-License-Identifier: GPL-2.0-or-later

#!/bin/bash

if [[ -z $GITHUB_WORKSPACE ]]; then
	GITHUB_WORKSPACE="${PWD%/*}"
fi

# The machine's architecture: x86_64 or aarch64.
arch=$(uname -m)

# Prepare Tools for building the AppImage. The checkrt plugin has no aarch64 script: the x86_64
# one makes the same AppRun, and its x86-64 files are replaced below.
wget --waitretry=3 --read-timeout=20 --timeout=15 --tries=5 -q https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-$arch.AppImage
wget --waitretry=3 --read-timeout=20 --timeout=15 --tries=5 -q https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-$arch.AppImage
wget --waitretry=3 --read-timeout=20 --timeout=15 --tries=5 -q https://github.com/linuxdeploy/linuxdeploy-plugin-checkrt/releases/download/continuous/linuxdeploy-plugin-checkrt-x86_64.sh

chmod a+x linuxdeploy-$arch.AppImage
chmod a+x linuxdeploy-plugin-qt-$arch.AppImage
chmod a+x linuxdeploy-plugin-checkrt-x86_64.sh

# The launcher is a Qt window: the Qt plugin copies Qt's libraries and plugins, the Wayland ones too.
export QMAKE=/usr/bin/qmake6
export EXTRA_QT_MODULES="waylandcompositor"
export EXTRA_PLATFORM_PLUGINS="libqwayland-egl.so;libqwayland-generic.so"

# Build AppImage
./linuxdeploy-$arch.AppImage --appdir AppDir
./linuxdeploy-plugin-checkrt-x86_64.sh --appdir AppDir
if [ "$arch" = aarch64 ]; then
	# The plugin's exec.so and libraries are x86-64: the AppRun's fallback libstdc++ and libgcc_s
	# are this machine's instead.
	rm AppDir/usr/optional/exec.so
	for path in /usr/lib/aarch64-linux-gnu/libstdc++.so.6 /lib/aarch64-linux-gnu/libgcc_s.so.1; do
		mkdir -p "AppDir/usr/optional/$(basename "$path")"
		cp "$path" "AppDir/usr/optional/$(basename "$path")/" || exit 1
	done
	# Recompiled mode's generator, which usr/bin/gr2port finds in usr/share/gr2port, with its
	# compiler (LINUX_LLVM: linux-llvm.sh's BUILD), which runs as clang and ld.lld, and its two
	# programs, so that a system needs no compiler of its own.
	toolchain=$PWD/recompiler-toolchain
	mkdir -p "$toolchain/bin" "$toolchain/lib"
	strip -o "$toolchain/bin/llvm" "$LINUX_LLVM/bin/llvm" || exit 1
	ln -s llvm "$toolchain/bin/clang"
	ln -s llvm "$toolchain/bin/ld.lld"
	cp -R "$LINUX_LLVM/lib/clang" "$toolchain/lib/" || exit 1
	cp "$LINUX_LLVM/LICENSE-llvm.txt" "$toolchain/" || exit 1
	for tool in scan recompile; do
		strip -o "$toolchain/bin/$tool" "$GITHUB_WORKSPACE/build/libgr2port-$tool.so" || exit 1
	done
	"$GITHUB_WORKSPACE/.github/workflows/scripts/recompiler-tree.sh" AppDir/usr/share/gr2port/recompiler "$toolchain" || exit 1
fi
# The checkrt plugin's AppRun splits a folder path that holds a space, uses an APPDIR that names
# another folder, and lists its desktop file with ls, whose output exported settings can change.
# The edits quote the path, unset the AppImage variables in that case, and use a glob instead.
sed -i \
	-e 's|-f \(${APPDIR:-$(dirname "$0")}\)|-f "\1"|' \
	-e '/^appdir=/i [ "$APPDIR" -ef "$(dirname "$0")" ] || unset APPDIR APPIMAGE ARGV0 OWD' \
	-e '/^desktopfile=$(ls -1 /c for desktopfile in "$appdir"/*.desktop; do break; done' \
	AppDir/AppRun
for line in 'readlink -f "${APPDIR:-$(dirname "$0")}"' \
	'[ "$APPDIR" -ef "$(dirname "$0")" ] || unset APPDIR APPIMAGE ARGV0 OWD' \
	'for desktopfile in "$appdir"/*.desktop; do break; done'; do
	if ! grep -qF -- "$line" AppDir/AppRun; then
		echo "AppDir/AppRun is missing or lacks $line: look at the checkrt plugin"
		exit 1
	fi
done
./linuxdeploy-$arch.AppImage --appdir AppDir -d "$GITHUB_WORKSPACE"/src/dist/gr2port.desktop  -e "$GITHUB_WORKSPACE"/build/gr2port -i "$GITHUB_WORKSPACE"/src/dist/gr2port.png --plugin qt --output appimage
mv GR2port-$arch.AppImage "Gravity Rush 2™.AppImage"
