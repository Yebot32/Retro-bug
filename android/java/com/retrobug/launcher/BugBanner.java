// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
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

/** Pixel Dusk stays static. Candy themes settle after one ambient loop. */
final class BugBanner extends View implements View.OnClickListener, SensorEventListener {
    private static final int TAP_COUNT = 3;
    private static final String[] LINES = {"Oh, hello! You found me!", "Me? I exist thanks to Yebot32!", "Like RetroBug? Bring a friend next time.",
            "Hey! Stop shaking me. I mean it.", "I said stop!"};
    // Mouth openings sampled from each clip's amplitude in 50 ms intervals.
    private static final String[] MOUTH = {
        "00333311333211000000012102222110000000000",
        "0033333210000013333103310000003310022323210022110102100000000",
        "0013320133010222032100000000033310033311210000211000000000",
        "0000333310003310113202211000000033333332011000000000000000000000000000000000000000000000000000000000000000000000",
        "000033003320002321100000000000000000000000000233010133221000133103200110000000000000000000000000000000000000000000"
    };
    private final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);
    private Bitmap art;
    private LauncherTheme skin;
    private static final int SPECIAL = 5;
    private final TextView caption;
    private final CharSequence original;
    private final LibraryScreen.Host host;
    private MediaPlayer voice;
    private int scene = -1;
    private long start, welcomeStart;
    private final ShakeDetector detector = new ShakeDetector();
    private final SensorManager sensors;
    private final Sensor accelerometer;
    private BannerScene animation;
    private boolean listening, nextAngry;

    BugBanner(Context c, TextView caption, LibraryScreen.Host host) {
        super(c);
        sensors = c.getSystemService(SensorManager.class);
        accelerometer = sensors == null ? null : sensors.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
        this.caption = caption;
        original = caption.getText();
        this.host = host;
        restyle();
        setFocusable(true);
        setOnClickListener(this);
    }

    void restyle() {
        if (skin == HoloTheme.theme) return;
        finish();
        skin = HoloTheme.theme;
        boolean special = skin != LauncherTheme.DUSK;
        animation = special ? new BannerScene(getContext()) : null;
        art = special ? null : BannerArt.resource(getContext(), "dusk");
        setContentDescription(special ? "RetroBug, " + skin.label + ". Hold for a surprise." : "RetroBug");
        setOnLongClickListener(special ? new OnLongClickListener() {
            @Override public boolean onLongClick(View view) {
                if (scene < 0) {
                    scene = SPECIAL;
                    detector.reset();
                    caption.setText(skin == LauncherTheme.KITKAT ? "Android 4.4" : "Android 8.0");
                    caption.setTextColor(HoloTheme.accent(getContext()));
                    beginMotion();
                }
                return true;
            }
        } : null);
        setLongClickable(special);
        invalidate();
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
        welcomeStart = SystemClock.uptimeMillis();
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
        if (animation == null) animation = new BannerScene(getContext());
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

    private int duration() {
        return scene < 0 ? 0 : scene == SPECIAL ? 2450 : MOUTH[scene].length() * 50 + 320;
    }

    private void beginMotion() {
        removeCallbacks(fallback);
        start = SystemClock.uptimeMillis();
        removeCallbacks(end);
        if (scene >= TAP_COUNT && scene != SPECIAL) postDelayed(nextCaption, scene == 4 ? 2250 : 4270);
        postDelayed(end, duration());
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
        else {
            welcomeStart = SystemClock.uptimeMillis();
            invalidate();
        }
        updateListener();
    }

    @Override protected void onDraw(Canvas c) {
        float scale = Math.min(getWidth() / 960f, getHeight() / 224f);
        c.save();
        c.translate((getWidth() - scale * 960) / 2, (getHeight() - scale * 224) / 2);
        c.scale(scale, scale);
        long now = SystemClock.uptimeMillis();
        int ms = start == 0 ? -1 : (int) (now - start);
        int duration = duration();
        boolean themed = skin != LauncherTheme.DUSK;
        long elapsed = now - welcomeStart;
        boolean ambient = themed && elapsed < BannerScene.BREEZE_MS && hasWindowFocus() && isShown() && getWindowVisibility() == VISIBLE
                && android.animation.ValueAnimator.areAnimatorsEnabled();
        if (themed) animation.setBreeze(ambient ? elapsed : 0);
        if (ms > 0 && ms < duration) {
            if (scene == SPECIAL) animation.tap(c, SPECIAL, ms, duration, 0);
            else if (scene >= TAP_COUNT) animation.draw(c, scene == 4, ms, headLift(ms));
            else animation.tap(c, scene, ms, duration, headLift(ms));
        } else if (themed) {
            animation.idle(c, ambient && scene < 0 ? elapsed : 0);
            if (ambient) postInvalidateDelayed(50);
        } else {
            c.drawBitmap(art, 0, 0, paint);
        }
        if (scene >= 0 && start != 0 && ms < duration) postInvalidateOnAnimation();
        c.restore();
    }

    private final Runnable nextCaption = new Runnable() {
        @Override public void run() { caption.setText(scene == 4 ? "Next time, you fix it." : "Sigh…"); }
    };

    private final Runnable end = new Runnable() {
        @Override public void run() { finish(); }
    };

    // Interpolate adjacent 50 ms speech samples at the display refresh rate.
    private float headLift(int ms) {
        String samples = MOUTH[scene];
        int i = ms / 50;
        if (i >= samples.length()) return 0;
        float a = samples.charAt(i) - '0';
        float b = i + 1 < samples.length() ? samples.charAt(i+1) - '0' : 0;
        float f = ms % 50 / 50f;
        return 2f * (a + (b-a)*f*f*(3-2*f));
    }
}
