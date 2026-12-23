// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// A game's OBB (its extra data file) for RetroBug's copy. The copy is renamed, so it looks in its own folder,
// Android/obb/<pkg>.rb/, for a file named for <pkg>.rb (ObbRules); nothing is there until RetroBug puts it there. The
// source is an OBB the player added for the game (kept in getFilesDir()/obb/<pkg>/), else the original game's own OBB
// in Android/obb/<pkg>/ when that is on the phone. Android lets an app that may install apps (this launcher) read and
// write Android/obb; the original's folder is only ever read. The copy's folder goes when the copy is uninstalled.
package com.retrobug.launcher;

import android.content.Context;
import android.net.Uri;
import android.os.Environment;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Enumeration;
import java.util.List;
import java.util.Locale;
import java.util.zip.CRC32;
import java.util.zip.CheckedInputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

final class ObbStore {
    private ObbStore() {}

    interface Progress {
        /** Bytes copied so far of `total`; on the copying thread. */
        void at(long done, long total);
    }

    static File obbRoot() { return new File(Environment.getExternalStorageDirectory(), "Android/obb"); }

    static File originalDir(Game g) { return new File(obbRoot(), g.packageName); }

    static File copyDir(Game g) { return new File(obbRoot(), g.copyPackage()); }

    static File addedDir(Context c, Game g) { return new File(c.getFilesDir(), "obb/" + g.packageName); }

    /** The OBBs to give the copy: the ones the player added, else the original game's. Empty when there are none. */
    static List<File> sources(Context c, Game g) {
        List<File> added = obbs(addedDir(c, g));
        return added.isEmpty() ? obbs(originalDir(g)) : added;
    }

    /** True when the sources are the player's added files (not the original game's). */
    static boolean added(Context c, Game g) { return !obbs(addedDir(c, g)).isEmpty(); }

    static List<File> installed(Game g) { return obbs(copyDir(g)); }

    static long size(List<File> files) {
        long n = 0;
        for (File f : files) n += f.length();
        return n;
    }

    private static List<File> obbs(File dir) {
        List<File> out = new ArrayList<>();
        File[] kids = dir.listFiles();
        if (kids == null) return out;
        Arrays.sort(kids);
        for (File f : kids) if (f.isFile() && ObbRules.isObb(f.getName())) out.add(f);
        return out;
    }

    // A new expansion can have the exact same name and size. Keep it pending across retries.
    private static File pending(File src) { return new File(src.getParentFile(), src.getName() + ".pending"); }

    private static boolean matches(File src, File dest, int uid) {
        return src.length() > 0 && !pending(src).exists() && dest.length() == src.length() && ownedBy(dest, uid);
    }

    /** True when every source is in the copy's folder under its copy name, at its size, and the copy's own file. */
    static boolean upToDate(Context c, Game g) {
        List<File> src = sources(c, g);
        if (src.isEmpty()) return true;
        int copyUid = copyUid(c, g);
        for (File s : src) {
            File t = new File(copyDir(g), ObbRules.copyName(s.getName(), g.packageName, g.versionCode, g.copyPackage()));
            if (!matches(s, t, copyUid)) return false;
        }
        return true;
    }

    private static int copyUid(Context c, Game g) {
        try {
            return c.getPackageManager().getApplicationInfo(g.copyPackage(), 0).uid;
        } catch (android.content.pm.PackageManager.NameNotFoundException e) {
            return -1;
        }
    }

    private static boolean ownedBy(File f, int uid) {
        try {
            return uid >= 0 && android.system.Os.stat(f.getAbsolutePath()).st_uid == uid;
        } catch (Exception e) {
            return false;
        }
    }

    private static Uri provider(Game g, String path) {
        return Uri.parse("content://" + g.copyPackage() + ShimPlan.SAVES_AUTHORITY_SUFFIX + "/" + path);
    }

    /**
     * Copies the sources into the copy's folder. The game reads its OBB as itself, so the copy writes it: its RetroBug
     * helper (RbSaveProvider) creates the folder and opens each file, and this streams the bytes in. Null when done;
     * otherwise the reason. Run off the UI thread.
     */
    static String install(Context c, Game g, Progress p) {
        // One copy per game at a time: the menu and a conversion's automatic install would write the same .part.
        synchronized (BUSY) {
            if (!BUSY.add(g.packageName)) return "This game's OBB is already being copied";
        }
        try {
            return installLocked(c, g, p);
        } catch (RuntimeException e) {
            return "Could not install the OBB: " + e;
        } finally {
            synchronized (BUSY) { BUSY.remove(g.packageName); }
        }
    }

    private static final java.util.Set<String> BUSY = new java.util.HashSet<>();

    /** Free space needed beyond the copy itself, so the phone is not filled to the last byte. */
    static final long SPACE_MARGIN = 64L << 20;

    private static String installLocked(Context c, Game g, Progress p) {
        List<File> src = sources(c, g);
        if (src.isEmpty()) return "This game has no OBB on this phone. Add its OBB file first.";
        File dir = copyDir(g);
        int copyUid = copyUid(c, g);
        if (copyUid < 0) return "The game's copy is missing";
        long need = 0;
        for (File s : src) {
            File t = new File(dir, ObbRules.copyName(s.getName(), g.packageName, g.versionCode, g.copyPackage()));
            if (s.length() == 0) return "Empty or unreadable OBB: " + s.getName();
            if (!matches(s, t, copyUid)) need += s.length();
        }
        long free = obbRoot().getUsableSpace();
        if (need > 0 && free < need + SPACE_MARGIN) {
            return "Not enough storage: the OBB needs " + ((need + SPACE_MARGIN) >> 20) + " MB free, the phone has "
                    + (free >> 20) + " MB";
        }
        // Anything this launcher put there itself (an earlier build did) is unreadable to the game: cleared first.
        File[] old = dir.listFiles();
        if (old != null) for (File f : old) if (ownedBy(f, android.os.Process.myUid())) f.delete();
        if (dir.isDirectory() && ownedBy(dir, android.os.Process.myUid())) dir.delete();
        android.content.ContentResolver cr = c.getContentResolver();
        try {
            android.os.Bundle b = SaveClient.callCopy(c, g, "obbPrepare", null);
            if (SaveClient.failure(b) != null) return "Could not open the OBB folder: " + SaveClient.failure(b);
        } catch (IllegalArgumentException e) {
            return SaveClient.OLD_COPY;  // a copy made before RetroBug's helper could take an OBB
        } catch (RuntimeException e) {
            return "Couldn't reach the game's copy: " + e.getMessage();
        }
        long total = size(src), done = 0;
        for (File s : src) {
            String name = ObbRules.copyName(s.getName(), g.packageName, g.versionCode, g.copyPackage());
            File t = new File(dir, name);
            if (matches(s, t, copyUid)) {
                done += s.length();
                p.at(done, total);
                continue;
            }
            try (InputStream in = new FileInputStream(s);
                 android.os.ParcelFileDescriptor pfd = cr.openFileDescriptor(provider(g, "obb/" + name + ".part"), "w");
                 OutputStream out = new FileOutputStream(pfd.getFileDescriptor())) {
                byte[] buf = new byte[1 << 20];
                long last = 0;
                for (int n; (n = in.read(buf)) > 0; ) {
                    out.write(buf, 0, n);
                    done += n;
                    if (done - last >= (8 << 20)) {
                        p.at(done, total);
                        last = done;
                    }
                }
            } catch (IOException | RuntimeException e) {
                new File(dir, name + ".part").delete();  // the launcher may delete in the folder (it can write Android/obb)
                return "Couldn't copy " + s.getName() + ": " + e.getMessage();
            }
            android.os.Bundle b = SaveClient.callCopy(c, g, "obbCommit", name);
            if (SaveClient.failure(b) != null) return "Could not finish " + name + ": " + SaveClient.failure(b);
            if (b.getLong("bytes", t.length()) != s.length()) return "Incomplete OBB transfer: " + name;
            if (addedDir(c, g).equals(s.getParentFile()) && pending(s).exists() && !pending(s).delete()) return "Could not clear the pending transfer for " + name;
            p.at(done, total);
        }
        return null;
    }

    /** Removes the copy's OBBs (never the original game's). */
    static String remove(Context c, Game g) {
        synchronized (BUSY) {
            if (!BUSY.add(g.packageName)) return "This game's OBB is still being copied.";
        }
        try {
            File[] files = copyDir(g).listFiles();
            if (files == null && copyDir(g).exists()) return "Android blocked access to the OBB folder.";
            if (files != null) for (File file : files) {
                if ((ObbRules.isObb(file.getName()) || file.getName().endsWith(".obb.part")) && !file.delete())
                    return "Android could not remove " + file.getName() + ". The added file was kept.";
            }
            for (File f : obbs(addedDir(c, g))) {
                if (!f.delete()) return "Could not remove the added file " + f.getName();
                pending(f).delete();
            }
            return null;
        } finally {
            synchronized (BUSY) { BUSY.remove(g.packageName); }
        }
    }

    /** Keeps expansions from a picked OBB, ZIP or XAPK. Null when done; otherwise the reason. */
    static String add(Context c, Game g, Uri uri, String name, Progress p) {
        String lowerName = name == null ? "" : name.toLowerCase(Locale.ROOT);
        boolean archive = lowerName.endsWith(".zip") || lowerName.endsWith(".xapk");
        if (!archive && !ObbRules.isObb(name)) return "Choose an .obb, .zip, or .xapk containing game data.";
        String required = ObbRules.requiredMainName(g.packageName, g.versionCode, g.packageName);
        if (!archive && ObbRules.wrongGame(name, g.packageName, g.copyPackage())) {
            return "This OBB is named for another game. Choose an expansion for " + g.packageName + ".";
        }
        if (!archive && required != null && lowerName.startsWith("main.") && !required.equals(name)) {
            return "This game version expects " + required + ".";
        }
        synchronized (BUSY) {
            if (!BUSY.add(g.packageName)) return "This game's OBB is already being copied";
        }
        try {
            return addLocked(c, g, uri, name, archive, required, p);
        } finally {
            synchronized (BUSY) { BUSY.remove(g.packageName); }
        }
    }

    private static String addLocked(Context c, Game g, Uri uri, String name, boolean archive, String required, Progress p) {
        File dir = addedDir(c, g);
        if (!dir.isDirectory() && !dir.mkdirs()) return "Couldn't create " + dir;
        File staging = null;
        try (InputStream in = c.getContentResolver().openInputStream(uri)) {
            if (in == null) return "The picker returned a file RetroBug can't open";
            staging = Files.createTempDirectory(dir.toPath(), ".import-").toFile();
            if (archive) {
                File cached = new File(staging, "game-data.zip");
                stageFile(in, cached, sizeOf(c, uri), p);
                unpack(cached, staging, g, p);
            } else {
                if (ObbRules.belongsTo(name, g.copyPackage())) {
                    name = name.substring(0, name.length() - g.copyPackage().length() - 4) + g.packageName + ".obb";
                }
                String safe = name.replaceAll("[^A-Za-z0-9._-]", "_");
                stageFile(in, new File(staging, safe), sizeOf(c, uri), p);
            }
            List<File> expansions = obbs(staging);
            if (expansions.isEmpty()) {
                return required == null ? "The ZIP contains no expansion for " + g.packageName + "."
                        : "The ZIP contains no " + required + ".";
            }
            if (archive && required != null && !new File(staging, required).isFile()) {
                return "The ZIP contains no " + required + ".";
            }
            for (File staged : expansions) {
                File target = new File(dir, staged.getName());
                pending(target).createNewFile();
                Files.move(staged.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE);
                String kind = target.getName().substring(0, target.getName().indexOf('.'));
                for (File old : obbs(dir)) {
                    if (!old.equals(target) && old.getName().startsWith(kind + ".")) {
                        Files.delete(old.toPath());
                        pending(old).delete();
                    }
                }
            }
            return null;
        } catch (IOException | SecurityException | IllegalArgumentException e) {
            return "Couldn't import game data: " + e.getMessage();
        } finally {
            if (staging != null) {
                File[] entries = staging.listFiles();
                if (entries != null) for (File f : entries) f.delete();
                staging.delete();
            }
        }
    }

    private static void unpack(File archive, File staging, Game g, Progress p) throws IOException {
        boolean main = false;
        boolean patch = false;
        // The central directory supports STORED entries with descriptors, which occur in real XAPKs.
        try (ZipFile zip = new ZipFile(archive)) {
            Enumeration<? extends ZipEntry> entries = zip.entries();
            while (entries.hasMoreElements()) {
                ZipEntry entry = entries.nextElement();
                String name = ObbRules.archiveName(entry.getName(), g.packageName, g.versionCode);
                if (name == null || entry.isDirectory()) continue;
                boolean isMain = name.startsWith("main.");
                if (isMain ? main : patch) {
                    throw new IOException("The archive contains multiple " + (isMain ? "main" : "patch") + " expansions");
                }
                try (CheckedInputStream in = new CheckedInputStream(zip.getInputStream(entry), new CRC32())) {
                    stageFile(in, new File(staging, name), entry.getSize(), p);
                    if (in.getChecksum().getValue() != entry.getCrc()) throw new IOException("Corrupt expansion " + name);
                }
                if (isMain) main = true;
                else patch = true;
            }
        }
    }

    private static void stageFile(InputStream in, File file, long size, Progress p) throws IOException {
        long budget = file.getParentFile().getUsableSpace() - SPACE_MARGIN;
        if (budget <= 0 || size > budget) throw new IOException("Not enough storage for " + file.getName());
        try (OutputStream out = new FileOutputStream(file)) {
            byte[] buf = new byte[1 << 20];
            long done = 0, last = 0;
            for (int n; (n = in.read(buf)) > 0; ) {
                done += n;
                if (done > budget) throw new IOException("Not enough storage for " + file.getName());
                out.write(buf, 0, n);
                if (done - last >= (8 << 20)) {
                    p.at(done, size);
                    last = done;
                }
            }
            if (done == 0) throw new IOException("Empty file " + file.getName());
            if (size >= 0 && done != size) throw new IOException("Incomplete file " + file.getName());
            p.at(done, size);
        }
    }

    /** The picked file's size from its provider, or -1 when it does not say. */
    private static long sizeOf(Context c, Uri uri) {
        try (android.database.Cursor q = c.getContentResolver().query(uri,
                new String[] {android.provider.OpenableColumns.SIZE}, null, null, null)) {
            if (q != null && q.moveToFirst() && !q.isNull(0)) return q.getLong(0);
        } catch (RuntimeException ignored) {
            // no size: copied without the check
        }
        return -1;
    }
}
