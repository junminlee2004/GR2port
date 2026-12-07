// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

package io.github.junminlee2004.gr2port;

import android.content.Context;
import android.net.Uri;
import android.os.Build;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import org.json.JSONException;
import org.json.JSONObject;

// A Vulkan driver package the player picked (Install Driver): a ZIP of meta.json, which names the
// driver and its library, beside the library and any files it loads, as libadrenotools' drivers
// come. Each goes to a folder of its own, numbered as installed, in drivers in the app's internal
// files folder, the only place the app may load code from; libmain.so lists and opens them there
// (device.cpp).
final class DriverPackage {
    private DriverPackage() {}

    // Installs the package and returns its folder's name. The message of what it throws is for
    // the player.
    static String install(Context context, Uri zip) throws IOException {
        File drivers = new File(context.getFilesDir(), "drivers");
        File unpacked = new File(drivers, ".new");
        delete(unpacked);
        if (!unpacked.mkdirs()) {
            throw new IOException("The driver could not be installed.");
        }
        try {
            unpack(context, zip, unpacked);
            JSONObject meta = meta(new File(unpacked, "meta.json"));
            String library = meta.optString("libraryName");
            if (library.isEmpty() || library.contains("/")
                || !isArm64Library(new File(unpacked, library))) {
                throw new IOException("This ZIP holds no driver.");
            }
            if (meta.optInt("minApi") > Build.VERSION.SDK_INT) {
                throw new IOException("This driver needs a newer Android.");
            }
            File folder;
            for (int number = 1;; number++) {
                folder = new File(drivers, Integer.toString(number));
                if (!folder.exists()) {
                    break;
                }
            }
            if (!unpacked.renameTo(folder)) {
                throw new IOException("The driver could not be installed.");
            }
            return folder.getName();
        } finally {
            delete(unpacked);
        }
    }

    // The ZIP's files at its root; a package keeps none in folders.
    private static void unpack(Context context, Uri zip, File into) throws IOException {
        InputStream in = context.getContentResolver().openInputStream(zip);
        if (in == null) {
            throw new IOException("The ZIP could not be read.");
        }
        try (ZipInputStream entries = new ZipInputStream(in)) {
            byte[] buffer = new byte[1 << 16];
            for (ZipEntry entry; (entry = entries.getNextEntry()) != null;) {
                String name = entry.getName();
                if (entry.isDirectory() || name.contains("/") || name.contains("\\")
                    || name.startsWith(".")) {
                    continue;
                }
                try (OutputStream out = new FileOutputStream(new File(into, name))) {
                    for (int count; (count = entries.read(buffer)) > 0;) {
                        out.write(buffer, 0, count);
                    }
                }
            }
        }
    }

    private static JSONObject meta(File file) throws IOException {
        if (!file.isFile()) {
            throw new IOException("This ZIP holds no driver.");
        }
        try {
            return new JSONObject(
                new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8));
        } catch (JSONException e) {
            throw new IOException("This ZIP holds no driver.");
        }
    }

    // Whether the file is a shared library for 64-bit ARM: ELF, 64-bit, little-endian, a shared
    // object (type 3) for AArch64 (machine 183).
    private static boolean isArm64Library(File file) throws IOException {
        byte[] header = new byte[20];
        try (InputStream in = new FileInputStream(file)) {
            if (in.read(header) != header.length) {
                return false;
            }
        } catch (IOException e) {
            return false;
        }
        return header[0] == 0x7f && header[1] == 'E' && header[2] == 'L' && header[3] == 'F'
            && header[4] == 2 && header[5] == 1 && header[16] == 3 && header[17] == 0
            && (header[18] & 0xff) == 183 && header[19] == 0;
    }

    private static void delete(File file) {
        File[] inside = file.listFiles();
        if (inside != null) {
            for (File each : inside) {
                delete(each);
            }
        }
        file.delete();
    }
}
