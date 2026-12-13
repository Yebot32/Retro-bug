// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.media.AudioAttributes;
import android.media.MediaPlayer;
import android.net.Uri;
import android.os.SystemClock;
import android.view.View;
import android.widget.TextView;

/** The static wordmark costs one bitmap draw. Only a tap schedules more frames. */
final class BugBanner extends View implements View.OnClickListener, SensorEventListener {
    private static final int TAP_COUNT = 3;
    private static final String[] LINES = {"Oh, hello! You found me!", "Me? I exist thanks to Yebot32!", "Like RetroBug? Bring a friend next time.",
            "Whoa, whoa, whoa! Stop that!", "Stop it already!"};
    // Mouth openings sampled from each clip's amplitude in 50 ms intervals.
    private static final String[] MOUTH = {
        "0033331333221100000001300222201000000000",
        "002333321000002333310330000001331012231321003321011210000000",
        "001332013301122103110000000013330033320210000121000000000",
        "0001333332210133332110132333322100000003330132210000000000000000000000000000000000000001111000000000000000000000",
        "000000013330231033333221100000000000000000000000023233013202211000000000000000000000000000000000000000000000000000"
    };
    private static final int GREEN = 0xffb8e76a, SHADE = 0xff88bd4d, INK = 0xff24384a;
    private final Paint paint = new Paint();
    private final Bitmap art;
    private final Rect sky = new Rect(196, 64, 202, 144);
    private final Rect stage = new Rect(202, 64, 289, 144);
    private final Rect letterSky = new Rect(299, 64, 305, 154);
    private final Rect letterArea = new Rect(308, 64, 366, 154);
    private final TextView caption;
    private final CharSequence original;
    private final LibraryScreen.Host host;
    private MediaPlayer voice;
    private int scene = -1;
    private long start;
    private final ShakeDetector detector = new ShakeDetector();
    private final SensorManager sensors;
    private final Sensor accelerometer;
    private ShakeScene shake;
    private boolean listening, nextAngry;

    BugBanner(Context c, TextView caption, LibraryScreen.Host host) {
        super(c);
        sensors = c.getSystemService(SensorManager.class);
        accelerometer = sensors == null ? null : sensors.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
        this.caption = caption;
        original = caption.getText();
        this.host = host;
        art = BitmapFactory.decodeResource(getResources(),
                getResources().getIdentifier("dusk", "drawable", c.getPackageName()));
        setContentDescription("RetroBug");
        setFocusable(true);
        setOnClickListener(this);
    }

    @Override public void onClick(View v) {
        if (scene < 0) react(java.util.concurrent.ThreadLocalRandom.current().nextInt(TAP_COUNT));
    }

    private void listen(boolean enable) {
        if (enable == listening || accelerometer == null) return;
        detector.reset();
        if (enable) listening = sensors.registerListener(this, accelerometer, SensorManager.SENSOR_DELAY_GAME);
        else {
            sensors.unregisterListener(this);
            listening = false;
        }
    }

    private void updateListener() {
        listen(isAttachedToWindow() && hasWindowFocus() && isShown() && getWindowVisibility() == VISIBLE);
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        updateListener();
    }

    @Override protected void onVisibilityChanged(View changedView, int visibility) {
        super.onVisibilityChanged(changedView, visibility);
        if (visibility != VISIBLE) finish();
        updateListener();
    }

    @Override protected void onWindowVisibilityChanged(int visibility) {
        super.onWindowVisibilityChanged(visibility);
        if (visibility != VISIBLE) finish();
        updateListener();
    }

    @Override public void onAccuracyChanged(Sensor sensor, int accuracy) {}

    @Override public void onSensorChanged(SensorEvent event) {
        if (listening) motion(event.timestamp / 1000000L, event.values[0], event.values[1], event.values[2]);
    }

    private void motion(long ms, float x, float y, float z) {
        if (scene >= 0 || !detector.sample(ms, x, y, z)) return;
        react(nextAngry ? 4 : 3);
        nextAngry = !nextAngry;
    }

    private void react(final int choice) {
        if (choice >= TAP_COUNT && shake == null) shake = new ShakeScene(getContext());
        scene = choice;
        detector.reset();
        caption.setText(LINES[choice]);
        caption.setTextColor(HoloTheme.accent(getContext()));
        start = 0;
        postDelayed(fallback, 350);
        if (host != null) host.speaking(true);
        try {
            voice = new MediaPlayer();
            voice.setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
                    .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build());
            voice.setOnErrorListener(new MediaPlayer.OnErrorListener() {
                @Override public boolean onError(MediaPlayer mp, int what, int extra) {
                    if (mp == voice) releaseVoice();
                    return true;
                }
            });
            voice.setOnPreparedListener(new MediaPlayer.OnPreparedListener() {
                @Override public void onPrepared(MediaPlayer mp) {
                    if (mp != voice) return;
                    if (start == 0) beginMotion();
                    mp.start();
                }
            });
            voice.setDataSource(getContext(), Uri.parse("android.resource://" +
                    getContext().getPackageName() + "/raw/bug" + choice));
            voice.prepareAsync();
        } catch (java.io.IOException | RuntimeException e) {
            android.util.Log.w("RetroBug", "Mascot voice unavailable", e);
            releaseVoice();
        }
    }

    private final Runnable fallback = new Runnable() {
        @Override public void run() {
            if (scene >= 0 && start == 0) {
                releaseVoice();
                beginMotion();
            }
        }
    };

    private void beginMotion() {
        removeCallbacks(fallback);
        start = SystemClock.uptimeMillis();
        removeCallbacks(end);
        if (scene >= TAP_COUNT) postDelayed(nextCaption, scene == 4 ? 2310 : 4270);
        postDelayed(end, MOUTH[scene].length() * 50L + 320L);
        invalidate();
    }

    private void releaseVoice() {
        if (voice != null) voice.release();
        voice = null;
    }

    void finish() {
        if (scene < 0) return;
        scene = -1;
        removeCallbacks(nextCaption);
        removeCallbacks(fallback);
        removeCallbacks(end);
        releaseVoice();
        if (host != null) host.speaking(false);
        caption.setText(original);
        caption.setTextColor(HoloTheme.TEXT_3);
        invalidate();
    }

    @Override protected void onDetachedFromWindow() {
        listen(false);
        finish();
        super.onDetachedFromWindow();
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (!focused) finish();
        updateListener();
    }

    @Override protected void onDraw(Canvas c) {
        float scale = Math.min(getWidth() / 960f, getHeight() / 224f);
        c.save();
        c.translate((getWidth() - scale * 960) / 2, (getHeight() - scale * 224) / 2);
        c.scale(scale, scale);
        int ms = start == 0 ? -1 : (int) (SystemClock.uptimeMillis() - start);
        int duration = scene < 0 ? 0 : MOUTH[scene].length() * 50 + 320;
        if (scene >= TAP_COUNT && ms >= 0 && ms < duration) {
            shake.draw(c, scene == 4, ms, headLift(ms));
            postInvalidateOnAnimation();
        } else {
            c.drawBitmap(art, 0, 0, paint);
            if (scene >= 0 && ms >= 0 && ms < duration) {
                drawBug(c, ms, duration);
                postInvalidateDelayed(40);
            }
        }
        c.restore();
    }

    private final Runnable nextCaption = new Runnable() {
        @Override public void run() { caption.setText(scene == 4 ? "See what you did?" : "Sigh…"); }
    };

    private final Runnable end = new Runnable() {
        @Override public void run() { finish(); }
    };

    private void box(Canvas c, int x, int y, int w, int h, int color) {
        paint.setColor(color);
        c.drawRect(x, y, x + w, y + h, paint);
    }

    // Open the existing seam under the eyes by lifting the entire head.
    private float headLift(int ms) {
        int frame = ms / 50;
        return frame < MOUTH[scene].length() ? (MOUTH[scene].charAt(frame) - '0') * 2f : 0f;
    }

    private void drawBug(Canvas c, int ms, int duration) {
        // Extend the adjacent vertical strip of sky behind the moving sprite.
        c.drawBitmap(art, sky, stage, paint);
        float motion = Math.min(1f, Math.min(ms / 320f, (duration - ms) / 300f));
        if (scene == 2) {
            hug(c, ms, duration);
            return;
        }
        int bounce = (int) (motion * (3 + 3 * Math.sin(ms * .012)));
        c.save();
        c.translate(203, 65 - bounce);
        c.scale(6, 6);
        c.save();
        c.translate(0, -headLift(ms) / 6f);
        box(c, 3, 2, 8, 3, GREEN);
        box(c, 4, 1, 6, 1, GREEN);
        box(c, 5, 0, 1, 1, GREEN);
        box(c, 8, 0, 1, 1, GREEN);
        box(c, 5, 2, 1, 1, INK);
        box(c, 8, 2, 1, 1, INK);
        if (scene == 0) {
            box(c, 4, 3, 1, 1, 0xffffba85);
            box(c, 9, 3, 1, 1, 0xffffba85);
        }
        c.restore();
        box(c, 3, 6, 8, 5, GREEN);
        box(c, 3, 10, 8, 1, SHADE);
        for (int x = 4; x <= 8; x += 4) {
            box(c, x, 11, 2, 2, GREEN);
            box(c, x, 12, 2, 1, SHADE);
        }
        if (scene == 0 && motion > .3f) {
            int hand = (int) Math.round(2 * Math.sin(ms * .018));
            box(c, 0, 6, 3, 2, GREEN);
            box(c, -1, 4, 2, 3, GREEN);
            box(c, hand / 2 - 1, 3, 2, 2, GREEN);
            box(c, hand - 1, 1, 2, 3, GREEN);
        } else box(c, 0, 6, 2, 4, GREEN);
        box(c, 12, 6, 2, 4, GREEN);
        c.restore();
    }

    // Move the R independently so the contact and release are visible even at phone size.
    private void letter(Canvas c, int color) {
        box(c, 0, 0, 2, 10, color);
        box(c, 0, 0, 6, 2, color);
        box(c, 5, 1, 2, 4, color);
        box(c, 0, 5, 6, 1, color);
        for (int i = 0; i < 4; i++) box(c, 2 + i, 6 + i, 2, 1, color);
    }

    private void hug(Canvas c, int ms, int duration) {
        float t = Math.min(1f, Math.min(ms / 510f, (duration - ms) / 370f));
        float reach = t * t * (3 - 2 * t);
        float squeeze = Math.max(0, (reach - .62f) / .38f);
        float rock = (float) Math.sin((ms - 510) * .004) * squeeze;
        int x = 203 + Math.round(26 * reach);
        int y = 65 - Math.round(12 * (float) Math.sin(Math.PI * reach) + 2 * rock);
        c.drawBitmap(art, letterSky, letterArea, paint);
        c.save();
        c.translate(x, y);
        // Feet and torso. Lift the outside foot while leaning into the letter.
        box(c, 48, 63, 12, 15, SHADE);
        box(c, 24 - Math.round(7 * squeeze), 63 - Math.round(6 * squeeze), 14, 15, SHADE);
        box(c, 18, 36, 48, 30, GREEN);
        box(c, 18, 61, 48, 5, SHADE);
        int far = 72 + Math.round(51 * reach);
        box(c, 62, 33, far - 60, 12, SHADE);
        box(c, far, 32, 12, 26, SHADE);
        c.save();
        c.rotate(12 * squeeze + rock, 48, 36);
        c.translate(6 * squeeze, -headLift(ms));
        box(c, 18, 12, 48, 19, GREEN);
        box(c, 24, 6, 36, 6, GREEN);
        box(c, 30, 0, 6, 6, GREEN);
        box(c, 48, 0, 6, 6, GREEN);
        for (int eye = 30; eye <= 48; eye += 18) {
            if (squeeze > .5f) {
                box(c, eye - 2, 16, 10, 3, INK);
                box(c, eye, 13, 6, 3, INK);
            } else box(c, eye, 12, 6, 6, INK);
            box(c, eye - 1, 21, 7, 4, 0xffffac89);
        }
        c.restore();
        c.restore();

        c.save();
        c.translate(309 - 8 * squeeze, 65);
        c.rotate(-8 * squeeze + rock, 0, 80);
        c.scale(8, 8);
        c.translate(0, 1);
        letter(c, 0xff282142);
        c.translate(0, -1);
        letter(c, 0xfffff6d9);
        c.restore();

        c.save();
        c.translate(x, y);
        // The near arm curls up across the front. The far hand curls back around the opposite edge.
        int wrist = 5 + Math.round(75 * reach);
        int handY = 48 - Math.round(16 * squeeze);
        // Three overlapping stepped segments, with a dark outline against the green torso.
        for (int pass = 0; pass < 2; pass++) {
            int edge = pass == 0 ? 3 : 0;
            int arm = pass == 0 ? INK : GREEN;
            int elbow = 6 + Math.round(26 * reach);
            int lift = Math.round(12 * squeeze);
            box(c, 5 - edge, 35 - edge, 12 + 2 * edge, 19 + 2 * edge, arm);
            box(c, 8 - edge, 44 - edge, elbow + 6 + 2 * edge, 11 + 2 * edge, arm);
            box(c, elbow - edge, 47 - edge, Math.max(10, wrist - elbow + 2 - lift) + 2 * edge,
                    11 + 2 * edge, arm);
            box(c, wrist - lift - edge, handY + 6 - edge, lift + 8 + 2 * edge,
                    51 - handY + 2 * edge, arm);
            box(c, wrist - edge, handY - edge, 16 + 2 * edge, 13 + 2 * edge, arm);
        }
        box(c, wrist + 3, handY - 3, 8, 4, GREEN);
        box(c, wrist + 9, handY + 6, 7, 2, SHADE);
        if (squeeze > 0) {
            int palm = far - Math.round(17 * squeeze);
            box(c, palm, 21, far - palm + 11, 19, INK);
            box(c, palm + 3, 24, far - palm + 5, 13, GREEN);
            box(c, palm + 6, 21, 9, 4, GREEN);
            box(c, palm + 3, 30, 8, 2, SHADE);
        }
        if (squeeze > .5f) {
            int top = -18 - Math.round(4 * rock);
            int pink = 0xffff9ca9;
            box(c, 52, top, 8, 5, pink);
            box(c, 64, top, 8, 5, pink);
            box(c, 52, top + 5, 20, 5, pink);
            box(c, 56, top + 10, 12, 4, pink);
            box(c, 60, top + 14, 4, 4, pink);
        }
        c.restore();
    }
}
