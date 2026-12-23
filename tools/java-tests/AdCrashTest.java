// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// Host tests for which background crashes a converted game survives (android/shim AdCrash).
package com.retrobug.shim;

public final class AdCrashTest {
    private static int checks = 0, failures = 0;

    private static void check(boolean ok, String what) {
        checks++;
        if (!ok) { failures++; System.out.println("FAIL " + what); }
    }

    private static Throwable from(String... classes) {
        StackTraceElement[] frames = new StackTraceElement[classes.length];
        for (int i = 0; i < classes.length; i++) frames[i] = new StackTraceElement(classes[i], "m", null, 1);
        Throwable t = new java.util.ConcurrentModificationException();
        t.setStackTrace(frames);
        return t;
    }

    public static void main(String[] args) {
        Throwable heyzap = from("java.util.LinkedList$ListItr", "com.heyzap.http.AsyncHttpClient", "java.lang.Thread");
        check(AdCrash.survivable(false, heyzap), "an ad library's background crash is survived");
        check(!AdCrash.survivable(true, heyzap), "the main thread is never kept alive after a crash");
        check(!AdCrash.survivable(false, from("java.util.ArrayList", "com.example.game.Loader")), "the game's own crash is not");
        Throwable error = new OutOfMemoryError();
        error.setStackTrace(heyzap.getStackTrace());
        check(!AdCrash.survivable(false, error), "errors are not survived");
        check(AdCrash.survivable(false, new RuntimeException("wrapped", heyzap)), "a wrapped cause counts");
        final int[] passed = {0};
        Thread.setDefaultUncaughtExceptionHandler((t, e) -> passed[0]++);
        AdCrash.install();
        Thread.setDefaultUncaughtExceptionHandler((t, e) -> passed[0] += 10);  // the game's own reporter, set later
        AdCrash.install();
        AdCrash.install();
        Thread.UncaughtExceptionHandler now = Thread.getDefaultUncaughtExceptionHandler();
        now.uncaughtException(new Thread(), heyzap);
        check(passed[0] == 0, "reinstalled over a later handler, the ad crash still stops here");
        now.uncaughtException(new Thread(), error);
        check(passed[0] == 10, "everything else goes once to the handler that was current, passed=" + passed[0]);
        System.out.println("AdCrashTest: " + checks + " checks, " + failures + " failures");
        if (failures > 0) System.exit(1);
    }
}
