// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// Host tests for the controller-to-touch mapping a converted game runs (android/shim PadMap).
package com.retrobug.shim;

import java.util.ArrayList;
import java.util.List;

public final class PadMapTest {
    private static int checks = 0, failures = 0;

    private static void check(boolean ok, String what) {
        checks++;
        if (!ok) { failures++; System.out.println("FAIL " + what); }
    }

    /** Records each touch frame as "action id@x,y [id@x,y ...]", the acting pointer first. */
    private static final class Log implements PadMap.Sink {
        final List<String> frames = new ArrayList<>();
        @Override public void touch(int action, int index, int[] ids, float[] x, float[] y) {
            StringBuilder s = new StringBuilder().append(action).append(' ')
                    .append(ids[index]).append('@').append(Math.round(x[index])).append(',').append(Math.round(y[index]));
            for (int i = 0; i < ids.length; i++) if (i != index) s.append(" +").append(ids[i]);
            frames.add(s.toString());
        }
        String take() { String s = String.join("; ", frames); frames.clear(); return s; }
    }

    private static PadMap map(Log log) {
        PadMap m = new PadMap(log);
        m.screen(1000, 600);
        return m;
    }

    public static void main(String[] args) {
        Log log = new Log();
        PadMap m = map(log);
        check(m.button(PadMap.A, true), "A is consumed");
        m.button(PadMap.A, true);  // a key repeat
        m.button(PadMap.A, false);
        check(log.take().equals("0 0@500,300; 1 0@500,300"), "A taps where the cursor starts, once per press");

        m.stick(1f, 0f, 0f, 0f);
        m.tick(0.5f);
        check(Math.round(m.cursorX()) == 800 && Math.round(m.cursorY()) == 300, "a full stick moves the cursor, x=" + m.cursorX());
        check(m.cursorShown(), "moving the stick shows the cursor");
        m.tick(5f);
        check(Math.round(m.cursorX()) == 999, "the cursor stops at the edge, x=" + m.cursorX());
        m.stick(0.1f, -0.1f, 0f, 0f);
        float x = m.cursorX();
        m.tick(1f);
        check(m.cursorX() == x, "a resting stick does not drift");
        m.tick(4f);
        check(!m.cursorShown(), "an idle cursor hides");
        check(log.take().isEmpty(), "moving the cursor alone touches nothing");

        m = map(log);
        m.button(PadMap.A, true);
        m.stick(0f, 1f, 0f, 0f);
        m.tick(0.25f);
        m.button(PadMap.A, false);
        check(log.take().equals("0 0@500,300; 2 0@500,450; 1 0@500,450"), "holding A while steering drags");

        m = map(log);
        m.button(PadMap.L1, true);
        m.button(PadMap.R1, true);
        m.button(PadMap.L1, false);
        m.button(PadMap.R1, false);
        check(log.take().equals("0 2@150,480; 5 3@850,480 +2; 6 2@150,480 +3; 1 3@850,480"),
                "shoulders hold the two sides together");

        m = map(log);
        check(m.button(PadMap.LEFT, true), "d-pad is consumed");
        for (int i = 0; i < 10; i++) m.tick(0.02f);
        m.button(PadMap.LEFT, false);
        String swipe = log.take();
        check(swipe.startsWith("0 1@500,300; 2 1@") && swipe.endsWith("1 1@320,300"), "d-pad swipes from the middle: " + swipe);

        m = map(log);
        m.stick(0f, 0f, 0f, -1f);
        m.stick(0f, 0f, 0f, -1f);
        for (int i = 0; i < 10; i++) m.tick(0.02f);
        m.stick(0f, 0f, 0f, 0f);
        String up = log.take();
        check(up.startsWith("0 1@500,300") && up.endsWith("1 1@500,120") && up.indexOf("0 1@", 1) < 0,
                "a hat swipes once however often it is reported: " + up);

        m = map(log);
        m.button(PadMap.X, true);
        m.button(PadMap.X, false);
        check(log.take().equals("0 4@500,300; 1 4@500,300"), "X taps the middle");
        check(!m.button(999, true), "an unmapped button is left to the game");

        m.button(PadMap.A, true);
        m.button(PadMap.R1, true);
        log.take();
        m.releaseAll();
        check(log.take().equals("6 0@500,300 +3; 1 3@850,480"), "leaving the screen lifts every finger");

        System.out.println("PadMapTest: " + checks + " checks, " + failures + " failures");
        if (failures > 0) System.exit(1);
    }
}
