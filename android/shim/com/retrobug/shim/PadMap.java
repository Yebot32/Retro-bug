// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// How a game controller drives a touch-only game, with no Android in it (Controller feeds it and turns its frames into
// MotionEvents). Sticks move an on-screen cursor; A is a finger at the cursor, so holding it while steering drags; the
// d-pad swipes from the middle of the screen; the shoulder buttons hold the left or right side; X taps the middle.
package com.retrobug.shim;

final class PadMap {
    /** One touch frame: MotionEvent's action codes, the acting pointer's index, and every finger that is down. */
    interface Sink {
        void touch(int action, int index, int[] ids, float[] x, float[] y);
    }

    static final int DOWN = 0, UP = 1, MOVE = 2, POINTER_DOWN = 5, POINTER_UP = 6;

    // android.view.KeyEvent's codes.
    static final int UP_KEY = 19, DOWN_KEY = 20, LEFT = 21, RIGHT = 22, CENTER = 23;
    static final int A = 96, X = 99, L1 = 102, R1 = 103, L2 = 104, R2 = 105;

    private static final int FINGER_A = 0, FINGER_SWIPE = 1, FINGER_LEFT = 2, FINGER_RIGHT = 3, FINGER_X = 4;
    private static final int FINGERS = 5;
    private static final float DEAD = 0.2f, SPEED = 1f, SWIPE = 0.3f, SWIPE_SECONDS = 0.1f, IDLE_SECONDS = 3f;

    private final Sink sink;
    private float width = 1, height = 1, cursorX, cursorY, stickX, stickY, idle = IDLE_SECONDS;
    private final boolean[] down = new boolean[FINGERS];
    private final float[] fingerX = new float[FINGERS], fingerY = new float[FINGERS];
    private boolean l1, l2, r1, r2;
    private int hatX, hatY;
    private float swipeAge, swipeDx, swipeDy;

    PadMap(Sink sink) { this.sink = sink; }

    void screen(int w, int h) {
        if (w <= 0 || h <= 0 || (w == width && h == height)) return;
        width = w;
        height = h;
        cursorX = w / 2f;
        cursorY = h / 2f;
    }

    float cursorX() { return cursorX; }
    float cursorY() { return cursorY; }
    boolean cursorShown() { return idle < IDLE_SECONDS; }

    /** True when there is something left to animate, so the caller keeps ticking. */
    boolean busy() { return stickX != 0 || stickY != 0 || down[FINGER_SWIPE] || cursorShown(); }

    /** True when the button belongs to the mapping (the game must not see it as well). */
    boolean button(int code, boolean pressed) {
        switch (code) {
            case A:
            case CENTER:
                if (pressed) {
                    idle = 0;
                    press(FINGER_A, cursorX, cursorY);
                } else {
                    release(FINGER_A);
                }
                return true;
            case X:
                if (pressed) press(FINGER_X, width / 2, height / 2);
                else release(FINGER_X);
                return true;
            case L1: l1 = pressed; side(FINGER_LEFT, l1 || l2, 0.15f); return true;
            case L2: l2 = pressed; side(FINGER_LEFT, l1 || l2, 0.15f); return true;
            case R1: r1 = pressed; side(FINGER_RIGHT, r1 || r2, 0.85f); return true;
            case R2: r2 = pressed; side(FINGER_RIGHT, r1 || r2, 0.85f); return true;
            case LEFT: direction(pressed ? -1 : 0, hatY); return true;
            case RIGHT: direction(pressed ? 1 : 0, hatY); return true;
            case UP_KEY: direction(hatX, pressed ? -1 : 0); return true;
            case DOWN_KEY: direction(hatX, pressed ? 1 : 0); return true;
            default:
                return false;
        }
    }

    /** The stick that steers the cursor, and the d-pad as hat axes. */
    void stick(float x, float y, float hx, float hy) {
        stickX = Math.abs(x) > DEAD ? x : 0;
        stickY = Math.abs(y) > DEAD ? y : 0;
        if (stickX != 0 || stickY != 0) idle = 0;
        direction(Math.round(hx), Math.round(hy));
    }

    void tick(float seconds) {
        if (stickX != 0 || stickY != 0) {
            float step = SPEED * Math.min(width, height) * seconds;
            cursorX = clamp(cursorX + stickX * step, width - 1);
            cursorY = clamp(cursorY + stickY * step, height - 1);
            idle = 0;
            if (down[FINGER_A]) move(FINGER_A, cursorX, cursorY);
        } else if (!down[FINGER_A]) {
            idle += seconds;
        }
        if (down[FINGER_SWIPE]) {
            swipeAge += seconds;
            float t = Math.min(1f, swipeAge / SWIPE_SECONDS);
            move(FINGER_SWIPE, width / 2 + swipeDx * t, height / 2 + swipeDy * t);
            if (t >= 1f) release(FINGER_SWIPE);
        }
    }

    /** Lifts every finger: the screen is going away. */
    void releaseAll() {
        for (int f = 0; f < FINGERS; f++) release(f);
        l1 = l2 = r1 = r2 = false;
        hatX = hatY = 0;
        stickX = stickY = 0;
    }

    /** A swipe starts when a direction is first reported, whether the d-pad arrives as keys, hat axes or both. */
    private void direction(int x, int y) {
        boolean newX = x != 0 && x != hatX, newY = y != 0 && y != hatY;
        hatX = x;
        hatY = y;
        if (!newX && !newY) return;
        release(FINGER_SWIPE);
        float length = SWIPE * Math.min(width, height);
        swipeDx = newX ? x * length : 0;
        swipeDy = newX ? 0 : y * length;
        swipeAge = 0;
        press(FINGER_SWIPE, width / 2, height / 2);
    }

    private void side(int finger, boolean held, float across) {
        if (held) press(finger, width * across, height * 0.8f);
        else release(finger);
    }

    private static float clamp(float v, float max) { return v < 0 ? 0 : v > max ? max : v; }

    private void press(int finger, float x, float y) {
        if (down[finger]) return;
        down[finger] = true;
        fingerX[finger] = x;
        fingerY[finger] = y;
        emit(count() == 1 ? DOWN : POINTER_DOWN, finger);
    }

    private void move(int finger, float x, float y) {
        fingerX[finger] = x;
        fingerY[finger] = y;
        emit(MOVE, finger);
    }

    private void release(int finger) {
        if (!down[finger]) return;
        emit(count() == 1 ? UP : POINTER_UP, finger);
        down[finger] = false;
    }

    private int count() {
        int n = 0;
        for (boolean d : down) if (d) n++;
        return n;
    }

    private void emit(int action, int finger) {
        int n = count(), at = 0, index = 0;
        int[] ids = new int[n];
        float[] x = new float[n], y = new float[n];
        for (int f = 0; f < FINGERS; f++) {
            if (!down[f]) continue;
            if (f == finger) index = at;
            ids[at] = f;
            x[at] = fingerX[f];
            y[at] = fingerY[f];
            at++;
        }
        sink.touch(action, index, ids, x, y);
    }
}
