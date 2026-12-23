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
        sameMascotSize(canvas, frame);
        for (LauncherTheme skin : LauncherTheme.values()) {
            verify(new BannerScene(sky, letters, skin), skin, canvas, frame, sky, letters);
        }
    }

    // Every skin's mascot stands about as tall as Pixel Dusk's. Measured on a blank banner, between
    // the KitKat sparkles and the first letter; only solid pixels count, so ambient dots do not.
    private static void sameMascotSize(Canvas canvas, Bitmap frame) {
        Bitmap blank = Bitmap.createBitmap(960, 224, Bitmap.Config.ARGB_8888);
        int dusk = 0;
        for (LauncherTheme skin : LauncherTheme.values()) {
            frame.eraseColor(0);
            new BannerScene(blank, blank, skin).idle(canvas, 0);
            int top = 224, bottom = -1;
            for (int y = 0; y < 224; y++)
                for (int x = 200; x < 296; x++)
                    if ((frame.getPixel(x, y) >>> 24) == 255) {
                        top = Math.min(top, y);
                        bottom = Math.max(bottom, y);
                    }
            int height = bottom - top + 1;
            System.out.println(skin + " mascot height " + height);
            if (skin == LauncherTheme.DUSK) dusk = height;
            else if (Math.abs(height - dusk) > 8)
                throw new AssertionError(skin + " mascot is " + height + " px, Pixel Dusk's " + dusk);
        }
    }

    private static void verify(BannerScene scene, LauncherTheme skin, Canvas canvas,
                               Bitmap frame, Bitmap sky, Bitmap letters) {
        int depth = canvas.getSaveCount();
        int bad = 0, intervals = 0, frames = 0;
        boolean faded = false;
        if (skin != LauncherTheme.DUSK) {
            scene.idle(canvas, 0);
            Bitmap resting = frame.copy(Bitmap.Config.ARGB_8888, false);
            for (int ms = 50; ms <= BannerScene.BREEZE_MS; ms += 50) {
                frame.eraseColor(0);
                scene.setBreeze(ms);
                scene.idle(canvas, ms);
                if (canvas.getSaveCount() != depth || frame.getPixel(500, 100) != letters.getPixel(500, 100))
                    throw new AssertionError(skin + " welcome at " + ms);
                if (ms == 1000 && frame.sameAs(resting)) throw new AssertionError("Missing welcome");
                frames++;
            }
            if (!frame.sameAs(resting)) throw new AssertionError(skin + " did not settle");
        }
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
        for (int reaction = 3; reaction <= 5; reaction++) {
            if (reaction == 5 && skin == LauncherTheme.DUSK) continue;
            int duration = reaction == 5 ? 2450 : reaction == 3 ? 5920 : 6020;
            for (int ms = 1; ms < duration; ms += 16) {
                frame.eraseColor(0);
                if (reaction == 5) scene.tap(canvas, reaction, ms, duration, 0);
                else scene.draw(canvas, reaction == 4, ms, 0);
                if (canvas.getSaveCount() != depth || (frame.getPixel(800, 105) >>> 24) != 255)
                    throw new AssertionError(skin + " scene " + reaction + " at " + ms);
                frames++;
            }
        }
        System.out.println(skin + " " + frames + " frames, " + bad + " faded, " + intervals + " intervals");
        if (bad != 0) throw new AssertionError("Banner opacity changed");
    }
}
