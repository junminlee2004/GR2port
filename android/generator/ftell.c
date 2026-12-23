// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

// The C library's ftell for the generator's programs: Android's writes the file's buffer out at
// every call, and the generator calls it at each instruction.

#include <stdio.h>
#include <stdio_ext.h>
#include <unistd.h>

long ftell(FILE* file) {
    if (__fwriting(file)) {
        // Where the written part ends, and what the buffer holds after it.
        const off_t written = lseek(fileno(file), 0, SEEK_CUR);
        if (written >= 0) {
            return (long)(written + (off_t)__fpending(file));
        }
    }
    return (long)ftello(file);
}
