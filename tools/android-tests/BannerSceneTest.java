// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

import android.graphics.Bitmap;
import android.graphics.Canvas;

// On-device app_process test. The heart must fade without changing the backdrop or lettering.
public final class BannerSceneTest {
    public static void main(String[] args) {
        Bitmap sky = Bitmap.createBitmap(960, 224, Bitmap.Config.ARGB_8888);
        Bitmap letters = Bitmap.createBitmap(960, 224, Bitmap.Config.ARGB_8888);
        Bitmap frame = Bitmap.createBitmap(960, 224, Bitmap.Config.ARGB_8888);
        sky.eraseColor(0xff254578);
        letters.eraseColor(0xfffff6de);
        Canvas canvas = new Canvas(frame);
        BannerScene scene = new BannerScene(sky, letters);
        int bad = 0, intervals = 0, frames = 0;
        boolean faded = false;
        for (int reaction : new int[] {2, 2, 0, 1}) {
            for (int ms = 1; ms < 3220; ms += 8) {
                frame.eraseColor(0);
                scene.tap(canvas, reaction, ms, 3220, 0);
                boolean changed = frame.getPixel(100, 100) != sky.getPixel(100, 100)
                        || frame.getPixel(500, 100) != letters.getPixel(500, 100);
                if (changed && !faded) {
                    intervals++;
                    System.out.println("Unexpected fade in scene " + reaction + " at " + ms + " ms");
                }
                faded = changed;
                if (changed) bad++;
                frames++;
            }
        }
        System.out.println(frames + " frames, " + bad + " faded, " + intervals + " intervals");
        if (bad != 0) throw new AssertionError("Banner opacity changed");
    }
}
