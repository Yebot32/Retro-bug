// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

/** Use the measured content area so rotation and split-screen resizing work without restarting. */
final class BannerLayout {
    private BannerLayout() {}

    static boolean sideBySide(int w, int h, float density) {
        return w >= 700 * density || (w >= 480 * density && h > 0 && w > h);
    }

    static int width(int available, boolean side, float density) {
        // Leave 272 dp for the count, settings and add button plus a 24 dp gutter.
        int logo = side ? Math.min(available * 45 / 100, available - Math.round(296 * density)) : available;
        return Math.min(logo, Math.round(540 * density));
    }

    static int height(int width) {
        return Math.round(width * (224f / 960f));
    }
}
