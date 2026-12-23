// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// Host tests for the thread-safe stand-in given to an old library's unguarded lists (android/shim RaceSafe).
package com.retrobug.shim;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.Iterator;
import java.util.LinkedList;
import java.util.List;
import java.util.Map;

public final class RaceSafeTest {
    private static int checks = 0, failures = 0;

    private static void check(boolean ok, String what) {
        checks++;
        if (!ok) { failures++; System.out.println("FAIL " + what); }
    }

    public static void main(String[] args) {
        Map<Object, Object> real = new HashMap<>();
        Map<Object, Object> map = RaceSafe.guard(real);
        LinkedList<Object> mine = new LinkedList<>();
        map.put("screen", mine);
        @SuppressWarnings("unchecked") List<Object> seen = (List<Object>) map.get("screen");
        mine.add("first");  // the library keeps using the list it made
        check(seen.size() == 1 && seen.contains("first"), "the stored list is still the library's own");
        seen.add("second");
        Iterator<Object> it = seen.iterator();
        it.next();
        seen.add("third");  // another request arrives mid-loop
        it.next();
        it.remove();
        check(mine.equals(java.util.Arrays.asList("first", "third")), "removing in a loop removes that entry only: " + mine);
        check(map.get("absent") == null, "a missing key stays missing");
        check(RaceSafe.guard(map) == map, "guarding twice changes nothing");

        final List<Object> shared = seen;
        final List<Throwable> thrown = java.util.Collections.synchronizedList(new ArrayList<Throwable>());
        Thread[] threads = new Thread[8];
        for (int t = 0; t < threads.length; t++) {
            threads[t] = new Thread(() -> {
                try {
                    for (int i = 0; i < 2000; i++) {
                        Object mineNow = new Object();
                        shared.add(mineNow);
                        for (Iterator<Object> each = shared.iterator(); each.hasNext(); ) {
                            if (each.next() == mineNow) each.remove();
                        }
                    }
                } catch (Throwable e) {
                    thrown.add(e);
                }
            });
            threads[t].start();
        }
        for (Thread t : threads) {
            try { t.join(); } catch (InterruptedException e) { throw new AssertionError(e); }
        }
        check(thrown.isEmpty(), "eight threads looping and removing: " + (thrown.isEmpty() ? "" : thrown.get(0)));
        check(shared.size() == 2, "each removed only its own, size=" + shared.size());
        java.util.concurrent.ThreadPoolExecutor pool = (java.util.concurrent.ThreadPoolExecutor) RaceSafe.cappedPool();
        final java.util.concurrent.CountDownLatch stuck = new java.util.concurrent.CountDownLatch(1);
        Throwable refused = null;
        try {
            for (int i = 0; i < 2000; i++) {
                pool.submit(() -> {
                    try { stuck.await(); } catch (InterruptedException ignored) { }
                });
            }
        } catch (Throwable e) {
            refused = e;
        }
        check(refused == null, "requests beyond the cap are dropped quietly: " + refused);
        check(pool.getPoolSize() <= 8, "2000 stuck requests start at most 8 threads, got " + pool.getPoolSize());
        check(pool.getQueue().size() <= 32, "and only a short queue waits, got " + pool.getQueue().size());
        stuck.countDown();
        pool.shutdown();
        System.out.println("RaceSafeTest: " + checks + " checks, " + failures + " failures");
        if (failures > 0) System.exit(1);
    }
}
