// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// Old advertising libraries race with themselves on today's faster, many-core devices and throw on a worker thread,
// which closes the game. Those crashes, and only those, end the worker instead of the game. No Android imports.
package com.retrobug.shim;

final class AdCrash implements Thread.UncaughtExceptionHandler {
    private static final String[] LIBRARIES = {"com.heyzap."};

    private final Thread.UncaughtExceptionHandler next;
    private final Thread main;

    private AdCrash(Thread.UncaughtExceptionHandler next, Thread main) {
        this.next = next;
        this.main = main;
    }

    /** Called on the main thread, again whenever a screen resumes: games and their libraries set handlers of their own. */
    static void install() {
        Thread.UncaughtExceptionHandler current = Thread.getDefaultUncaughtExceptionHandler();
        if (current instanceof AdCrash) return;
        Thread.setDefaultUncaughtExceptionHandler(new AdCrash(current, Thread.currentThread()));
    }

    static boolean survivable(boolean mainThread, Throwable t) {
        if (mainThread) return false;
        for (int depth = 0; t != null && depth < 8; t = t.getCause(), depth++) {
            if (!(t instanceof RuntimeException)) return false;
            for (StackTraceElement frame : t.getStackTrace()) {
                for (String library : LIBRARIES) {
                    if (frame.getClassName().startsWith(library)) return true;
                }
            }
        }
        return false;
    }

    @Override public void uncaughtException(Thread thread, Throwable t) {
        if (survivable(thread == main, t)) {
            System.err.println("RBSHIM: ad library crash on " + thread.getName() + " ignored: " + t);
            return;
        }
        if (next != null) next.uncaughtException(thread, t);
    }
}
