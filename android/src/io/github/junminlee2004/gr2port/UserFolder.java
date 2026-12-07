// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

package io.github.junminlee2004.gr2port;

import android.content.Context;
import android.content.SharedPreferences;
import java.io.File;
import java.io.IOException;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;

// GR2port's user folder (settings, saves, logs and caches) in a folder the player chose outside
// the app's own, where the phone's file app reaches it and the app's uninstall leaves it. The app
// remembers the folder, and libmain.so reads it from GR2PORT_USER_DIR as it loads
// (path_util.cpp). A folder the player picks gets a userdata folder in it, unless it is a user
// folder itself.
final class UserFolder {
    static final String NAME = "userdata";
    // The file that tells a user folder.
    private static final String MARK = "config.json";
    private static final String PREFERENCES = "folders";
    private static final String CHOSEN = "user";
    // The folder the player picked, which the files move to before libmain.so loads.
    private static final String MOVE_TO = "move_to";

    enum Moved {
        MOVED,
        // A user folder with files was there already, and the one the files were in stays.
        KEPT,
        FAILED,
    }

    private UserFolder() {}

    private static SharedPreferences preferences(Context context) {
        return context.getSharedPreferences(PREFERENCES, Context.MODE_PRIVATE);
    }

    // The user folder, or null before the player chose one.
    static String chosen(Context context) {
        return preferences(context).getString(CHOSEN, null);
    }

    static String moveTo(Context context) {
        return preferences(context).getString(MOVE_TO, null);
    }

    static void setMoveTo(Context context, File folder) {
        preferences(context).edit().putString(MOVE_TO, folder.getPath()).commit();
    }

    // The user folder as the files moved: to the picked one unless they could not.
    static void moved(Context context, File folder, Moved result) {
        SharedPreferences.Editor editor = preferences(context).edit().remove(MOVE_TO);
        if (result != Moved.FAILED) {
            editor.putString(CHOSEN, folder.getPath());
        }
        editor.commit();
    }

    // Where the files were before the player chose: userdata in the app's own folder.
    static File old(Context context) {
        return new File(context.getExternalFilesDir(null), NAME);
    }

    // The user folder for a folder the player picked.
    static File of(File picked) {
        return new File(picked, MARK).isFile() ? picked : new File(picked, NAME);
    }

    // Whether folder is inside within, or is it.
    static boolean inside(File folder, File within) {
        try {
            String path = folder.getCanonicalPath() + "/";
            return path.startsWith(within.getCanonicalPath() + "/");
        } catch (IOException e) {
            return false;
        }
    }

    // Moves the files of from, which may be missing, to to, which is made. A copy where the
    // folders are on different storage keeps the files' dates, by which the game tells the newest
    // save.
    static Moved move(File from, File to) {
        String[] there = to.list();
        if (there != null && there.length > 0) {
            return Moved.KEPT;
        }
        if (!from.isDirectory()) {
            return to.mkdirs() || to.isDirectory() ? Moved.MOVED : Moved.FAILED;
        }
        to.delete();
        to.getParentFile().mkdirs();
        if (from.renameTo(to)) {
            return Moved.MOVED;
        }
        try {
            copy(from.toPath(), to.toPath());
        } catch (IOException e) {
            delete(to);
            return Moved.FAILED;
        }
        delete(from);
        return Moved.MOVED;
    }

    private static void copy(Path from, Path to) throws IOException {
        Files.createDirectories(to);
        try (DirectoryStream<Path> inside = Files.newDirectoryStream(from)) {
            for (Path each : inside) {
                Path into = to.resolve(each.getFileName().toString());
                if (Files.isDirectory(each, LinkOption.NOFOLLOW_LINKS)) {
                    copy(each, into);
                } else {
                    Files.copy(each, into, StandardCopyOption.COPY_ATTRIBUTES);
                }
            }
        }
        Files.setLastModifiedTime(to, Files.getLastModifiedTime(from));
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
