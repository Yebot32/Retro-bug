// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// Game controller support for touch-only games: every screen of the game has its window callback wrapped, gamepad keys
// and sticks are taken there and turned into touches by PadMap, and the touches are dispatched to that screen (its views,
// then the activity's onTouchEvent). Android refuses injected input, so a game that reads touches only from a native
// input queue is not reached. A player whose game reads controllers itself switches this off in the launcher (pad=game).
package com.retrobug.shim;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;

import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;

final class Controller implements PadMap.Sink {
    private final PadMap map = new PadMap(this);
    private final Handler main = new Handler(Looper.getMainLooper());
    private Cursor cursor;
    private Activity activity;
    private long downTime, lastTick;
    private boolean ticking;

    static void install(Context ctx) {
        Context app = ctx.getApplicationContext() != null ? ctx.getApplicationContext() : ctx;
        if (!(app instanceof Application)) return;
        final Controller c = new Controller();
        ((Application) app).registerActivityLifecycleCallbacks(new Shims.Lifecycle() {
            @Override public void onActivityResumed(Activity a) { c.attach(a); }
            @Override public void onActivityPaused(Activity a) { c.detach(a); }
        });
        Log.i(Shims.TAG, "controller: buttons and sticks drive touch");
    }

    private void attach(Activity a) {
        activity = a;
        Window w = a.getWindow();
        final Window.Callback real = w.getCallback();
        if (real == null || (Proxy.isProxyClass(real.getClass()) && Proxy.getInvocationHandler(real) instanceof Wrap)) return;
        w.setCallback((Window.Callback) Proxy.newProxyInstance(Window.Callback.class.getClassLoader(),
                new Class<?>[] {Window.Callback.class}, new Wrap(real)));
    }

    private void detach(Activity a) {
        if (activity != a) return;
        map.releaseAll();
        if (cursor != null && cursor.getParent() != null) ((ViewGroup) cursor.getParent()).removeView(cursor);
        cursor = null;
        activity = null;
    }

    private final class Wrap implements InvocationHandler {
        private final Window.Callback real;

        Wrap(Window.Callback real) { this.real = real; }

        @Override public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
            try {
                if ("dispatchKeyEvent".equals(m.getName())) {
                    KeyEvent e = (KeyEvent) args[0];
                    if (fromPad(e.getSource())) {
                        int code = e.getKeyCode();
                        if (code == KeyEvent.KEYCODE_BUTTON_B || code == KeyEvent.KEYCODE_BUTTON_START
                                || code == KeyEvent.KEYCODE_BUTTON_SELECT) {
                            return real.dispatchKeyEvent(new KeyEvent(e.getDownTime(), e.getEventTime(), e.getAction(),
                                    KeyEvent.KEYCODE_BACK, e.getRepeatCount()));
                        }
                        if (key(code, e.getAction() == KeyEvent.ACTION_DOWN)) return true;
                    }
                } else if ("dispatchGenericMotionEvent".equals(m.getName())) {
                    MotionEvent e = (MotionEvent) args[0];
                    if ((e.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                            && e.getActionMasked() == MotionEvent.ACTION_MOVE) {
                        sticks(e);
                        return true;
                    }
                } else if ("equals".equals(m.getName()) && args != null && args.length == 1) {
                    return proxy == args[0];
                }
                return m.invoke(real, args);
            } catch (InvocationTargetException e) {
                throw e.getCause();
            }
        }
    }

    private static boolean fromPad(int source) {
        return (source & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                || (source & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
    }

    private boolean key(int code, boolean down) {
        measure();
        boolean used = map.button(code, down);
        if (used) animate();
        return used;
    }

    private void sticks(MotionEvent e) {
        measure();
        float x = e.getAxisValue(MotionEvent.AXIS_X), y = e.getAxisValue(MotionEvent.AXIS_Y);
        float rx = e.getAxisValue(MotionEvent.AXIS_Z), ry = e.getAxisValue(MotionEvent.AXIS_RZ);
        if (Math.abs(rx) + Math.abs(ry) > Math.abs(x) + Math.abs(y)) {  // whichever stick is pushed further
            x = rx;
            y = ry;
        }
        map.stick(x, y, e.getAxisValue(MotionEvent.AXIS_HAT_X), e.getAxisValue(MotionEvent.AXIS_HAT_Y));
        animate();
    }

    private void measure() {
        if (activity == null) return;
        View decor = activity.getWindow().getDecorView();
        map.screen(decor.getWidth(), decor.getHeight());
    }

    private void animate() {
        drawCursor();
        if (ticking) return;
        ticking = true;
        lastTick = SystemClock.uptimeMillis();
        main.postDelayed(tick, 16);
    }

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            long now = SystemClock.uptimeMillis();
            map.tick((now - lastTick) / 1000f);
            lastTick = now;
            drawCursor();
            if (activity != null && map.busy()) main.postDelayed(this, 16);
            else ticking = false;
        }
    };

    @Override public void touch(int action, int index, int[] ids, float[] x, float[] y) {
        long now = SystemClock.uptimeMillis();
        if (action == PadMap.DOWN) downTime = now;
        int n = ids.length;
        MotionEvent.PointerProperties[] who = new MotionEvent.PointerProperties[n];
        MotionEvent.PointerCoords[] where = new MotionEvent.PointerCoords[n];
        for (int i = 0; i < n; i++) {
            who[i] = new MotionEvent.PointerProperties();
            who[i].id = ids[i];
            who[i].toolType = MotionEvent.TOOL_TYPE_FINGER;
            where[i] = new MotionEvent.PointerCoords();
            where[i].x = x[i];
            where[i].y = y[i];
            where[i].pressure = 1;
            where[i].size = 1;
        }
        MotionEvent e = MotionEvent.obtain(downTime, now, action | (index << MotionEvent.ACTION_POINTER_INDEX_SHIFT),
                n, who, where, 0, 0, 1, 1, 0, 0, InputDevice.SOURCE_TOUCHSCREEN, 0);
        if (activity != null) activity.dispatchTouchEvent(e);  // the views, then the activity's own onTouchEvent
        e.recycle();
    }

    private void drawCursor() {
        if (activity == null) return;
        if (!map.cursorShown()) {
            if (cursor != null) cursor.setVisibility(View.GONE);
            return;
        }
        ViewGroup decor = (ViewGroup) activity.getWindow().getDecorView();
        if (cursor == null || cursor.getParent() != decor) {
            cursor = new Cursor(activity);
            decor.addView(cursor, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT));
        }
        cursor.setVisibility(View.VISIBLE);
        cursor.invalidate();
    }

    /** The pointer the stick moves: a ring drawn over the game, which never takes touches. */
    private final class Cursor extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);

        Cursor(Context c) {
            super(c);
            setClickable(false);
            setFocusable(false);
        }

        @Override protected void onDraw(Canvas canvas) {
            float d = getResources().getDisplayMetrics().density;
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(4 * d);
            paint.setColor(0xCC000000);
            canvas.drawCircle(map.cursorX(), map.cursorY(), 12 * d, paint);
            paint.setStrokeWidth(2 * d);
            paint.setColor(0xFFFFFFFF);
            canvas.drawCircle(map.cursorX(), map.cursorY(), 12 * d, paint);
        }
    }
}
