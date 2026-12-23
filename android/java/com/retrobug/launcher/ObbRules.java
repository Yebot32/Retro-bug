// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// The name an OBB gets in a converted copy's own OBB folder. A game finds its OBB as getObbDir() +
// "main.<versionCode>.<getPackageName()>.obb" (the APK expansion convention); in the copy both parts carry the new
// package, so the file sits in Android/obb/<pkg>.rb/ named for <pkg>.rb. A game's own naming (its package at the end)
// keeps its shape with the package swapped; a file named any other way becomes the game's main OBB.
package com.retrobug.launcher;

import java.util.Locale;

final class ObbRules {
    private ObbRules() {}

    static boolean isObb(String name) {
        return name != null && name.toLowerCase(Locale.ROOT).endsWith(".obb");
    }

    /** True when `name` is an OBB named for `pkg` (ends ".<pkg>.obb"). */
    static boolean belongsTo(String name, String pkg) {
        return name != null && name.toLowerCase(Locale.ROOT).endsWith(("." + pkg + ".obb").toLowerCase(Locale.ROOT));
    }

    /** Accept custom filenames but refuse a standard expansion explicitly named for another game. */
    static boolean wrongGame(String name, String pkg, String copy) {
        return name != null && name.toLowerCase(Locale.ROOT).matches("(main|patch)[.][0-9]+[.][a-z0-9._-]+[.]obb")
                && !belongsTo(name, pkg) && !belongsTo(name, copy);
    }

    /** An Android expansion at the archive root or in a package folder. */
    static String archiveName(String path, String pkg, long version) {
        for (String segment : path.split("/", -1)) {
            if (segment.isEmpty() || segment.equals(".") || segment.equals("..")) return null;
        }
        if (path.indexOf('\\') >= 0 || path.indexOf(':') >= 0) return null;
        int slash = path.lastIndexOf('/');
        if (slash >= 0 && !path.substring(0, slash).endsWith("/" + pkg)
                && !path.substring(0, slash).equals(pkg)) return null;
        String name = path.substring(slash + 1);
        if (!name.matches("(main|patch)\\.[0-9]+\\.[A-Za-z0-9._-]+\\.obb") || !belongsTo(name, pkg)) return null;
        String required = requiredMainName(pkg, version, pkg);
        return required != null && name.startsWith("main.") && !required.equals(name) ? null : name;
    }

    /** Exact expansion names confirmed for particular APK versions, including their renamed copies. */
    static String requiredMainName(String pkg, long version, String installedPackage) {
        Integer providerVersion = providerMainVersion(pkg, version);
        if (providerVersion != null) return "main." + providerVersion + "." + installedPackage + ".obb";
        if (("com.sega.ssasr".equals(pkg) && version == 20)
                || ("com.fanta.fruitslam".equals(pkg) && version == 18)) {
            return "main." + version + "." + installedPackage + ".obb";
        }
        return null;
    }

    /** The version used by the shipped native loader rather than the APK's store version. */
    static Integer providerMainVersion(String pkg, long version) {
        return "com.sega.sonic.transformed".equals(pkg) && version == 113531960 ? 111545628 : null;
    }

    /** The file name in the copy's OBB folder for an OBB of the original game `pkg` (versionCode `vc`). */
    static String copyName(String name, String pkg, long vc, String copyPackage) {
        if (providerMainVersion(pkg, vc) != null && name.equals("main." + vc + "." + pkg + ".obb")) {
            return requiredMainName(pkg, vc, copyPackage);
        }
        if (belongsTo(name, pkg)) {
            String base = name.substring(0, name.length() - (pkg.length() + ".obb".length()));
            return base + copyPackage + ".obb";
        }
        return "main." + vc + "." + copyPackage + ".obb";
    }
}
