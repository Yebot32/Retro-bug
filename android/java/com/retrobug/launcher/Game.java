// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// One game in the library: an installed original, an APK the player added, or both (the same package). Its state
// says what a tap does — convert it or open its installed copy.
package com.retrobug.launcher;

import java.io.File;

final class Game {
    enum State { NOT_CONVERTED, CONVERTING, READY, UNREADABLE }

    /** The library key: the original's package name (or the file name for an APK whose manifest could not be read). */
    final String key;
    final String packageName;
    final String label;
    final long versionCode;
    /** The original APK for conversion or the installed copy's APK for artwork and details. */
    final File apk;
    final boolean installed;
    final boolean added;
    /** An installed RetroBug copy whose original APK is unavailable in the library. */
    boolean copyOnly;
    volatile State state;
    /** The APK the player added for this game, when there is one (found by the scan, so the menu never looks). */
    File addedFile;
    /**
     * False for a game with no Java code of its own (hasCode="false"): its copy carries no settings provider, so the
     * CPU and overlay settings cannot reach it.
     */
    boolean hasCode = true;
    /** Why an UNREADABLE game cannot be offered, in the player's words; null for the plain "can't read this file". */
    String why;
    /** The class the launcher starts, as the scan found it: what decides whether the game is a NativeActivity (C31). */
    String launcher;

    Game(String key, String packageName, String label, long versionCode, File apk, boolean installed, boolean added,
         State state) {
        this.key = key;
        this.packageName = packageName;
        this.label = label;
        this.versionCode = versionCode;
        this.apk = apk;
        this.installed = installed;
        this.added = added;
        this.state = state;
    }

    /** The sentence an UNREADABLE tile and its tap show. */
    String reason() { return why != null ? why : "Can't read this file"; }

    Game unplayable(String why) {
        this.state = State.UNREADABLE;
        this.why = why;
        return this;
    }

    /** The alternate name leaves a pre-existing 32-bit copy and its data intact. */
    String copySuffix = ApkRepackager.RENAME_SUFFIX;

    /** The converted copy's package. */
    String copyPackage() { return packageName + copySuffix; }

    boolean hasConversionSource() { return !copyOnly && apk != null && apk.isFile(); }
}
