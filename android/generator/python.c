// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// Python as a program for recompiled mode's generator: python.org's Python for Android is only a
// library (libpython), which the APK holds beside this program.

int Py_BytesMain(int argc, char** argv);

int main(int argc, char** argv) {
    return Py_BytesMain(argc, argv);
}
