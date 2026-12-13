// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

public final class ShakeDetectorTest {
    private static int checks;
    private static void check(boolean result, String msg) {
        if (!result) throw new AssertionError(msg);
        checks++;
    }

    private static int run(float... sequence) {
        ShakeDetector d = new ShakeDetector();
        long time = 1000;
        int count = 0;
        for (float f : sequence) {
            if (d.sample(time, f, 0, 9.81f)) count++;
            time += 40;
        }
        return count;
    }

    public static void main(String[] args) {
        check(run(0, 0, 18, 0, 0, 0, 0, 0) == 0, "single bump");
        check(run(0, 13, 0, 0, 14, 0, 0, 16) == 0, "same direction");
        check(run(0, 3, 1, -4, 3, -2, 2, -1) == 0, "noise");
        check(run(0, 1, 16, 9, 0, -14, -8, 0, 16) == 1, "alternating");
        check(run(0, -14, -6, 0, 15, 7, 0, -17) == 1, "reverse");
        ShakeDetector d = new ShakeDetector();
        boolean fired = false;
        for (int i = 0; i < 100; i++) {
            double a = Math.PI * i / 100;
            fired |= d.sample(1000 + i * 20, (float)Math.sin(a)*9.81f, (float)Math.cos(a)*9.81f, 0);
        }
        check(!fired, "rotating the display");
        d.reset();
        d.sample(5000, 0, 9.8f, 0);
        d.sample(5100, 0, 9.8f, 16);
        d.sample(5200, 0, 9.8f, -15);
        check(!d.sample(5900, 0, 9.8f, 15), "expired gesture");
        d.sample(6000, 0, 9.8f, -15);
        d.reset();
        check(!d.sample(6100, 0, 9.8f, 18), "lost focus");
        System.out.println("ShakeDetectorTest: " + checks + " checks, 0 failures");
    }
}
