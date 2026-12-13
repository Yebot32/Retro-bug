// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.media.AudioAttributes;
import android.media.MediaPlayer;
import android.net.Uri;
import android.os.SystemClock;
import android.view.View;
import android.widget.TextView;

/** The static wordmark costs one bitmap draw. Only a tap schedules more frames. */
final class BugBanner extends View implements View.OnClickListener {
    private static final String[] LINES = {"Hello!", "I exist thanks to Yebot32!", "Please support us if you can!"};
    // Mouth openings sampled from each clip's amplitude in 50 ms intervals.
    private static final String[] MOUTH = {
        "000013233333333320000",
        "00033330133320000333310001323312333000033233013333200000",
        "00000233100131333320133000002301310333323300000"
    };
    private static final int GREEN = 0xffb8e76a, SHADE = 0xff88bd4d, INK = 0xff24384a;
    private final Paint paint = new Paint();
    private final Bitmap art;
    private final Rect sky = new Rect(196, 64, 202, 144);
    private final Rect stage = new Rect(202, 64, 289, 144);
    private final TextView caption;
    private final CharSequence original;
    private final LibraryScreen.Host host;
    private MediaPlayer voice;
    private int scene = -1;
    private long start;

    BugBanner(Context c, TextView caption, LibraryScreen.Host host) {
        super(c);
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
        if (scene < 0) react(java.util.concurrent.ThreadLocalRandom.current().nextInt(LINES.length));
    }

    private void react(final int choice) {
        scene = choice;
        caption.setText(LINES[choice]);
        caption.setTextColor(HoloTheme.accent(getContext()));
        beginMotion();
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
                    beginMotion();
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

    private void beginMotion() {
        start = SystemClock.uptimeMillis();
        removeCallbacks(end);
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
        removeCallbacks(end);
        releaseVoice();
        if (host != null) host.speaking(false);
        caption.setText(original);
        caption.setTextColor(HoloTheme.TEXT_3);
        invalidate();
    }

    @Override protected void onDetachedFromWindow() {
        finish();
        super.onDetachedFromWindow();
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (!focused) finish();
    }

    @Override protected void onDraw(Canvas c) {
        float scale = Math.min(getWidth() / 960f, getHeight() / 224f);
        c.save();
        c.translate((getWidth() - scale * 960) / 2, (getHeight() - scale * 224) / 2);
        c.scale(scale, scale);
        c.drawBitmap(art, 0, 0, paint);
        if (scene >= 0) {
            int ms = (int) (SystemClock.uptimeMillis() - start);
            int duration = MOUTH[scene].length() * 50 + 320;
            if (ms < duration) {
                drawBug(c, ms, duration);
                postInvalidateDelayed(40);
            }
        }
        c.restore();
    }

    private final Runnable end = new Runnable() {
        @Override public void run() { finish(); }
    };

    private void box(Canvas c, int x, int y, int w, int h, int color) {
        paint.setColor(color);
        c.drawRect(x, y, x + w, y + h, paint);
    }

    private void drawBug(Canvas c, int ms, int duration) {
        // Extend the adjacent vertical strip of sky behind the moving sprite.
        c.drawBitmap(art, sky, stage, paint);
        float motion = Math.min(1f, Math.min(ms / 320f, (duration - ms) / 300f));
        int slide = scene == 2 ? Math.round(41 * motion) : 0;
        int bounce = (int) (motion * (3 + 3 * Math.sin(ms * .012)));
        c.save();
        c.translate(203 + slide, 65 - bounce);
        c.scale(6, 6);
        box(c, 3, 2, 8, 3, GREEN);
        box(c, 4, 1, 6, 1, GREEN);
        box(c, 5, 0, 1, 1, GREEN);
        box(c, 8, 0, 1, 1, GREEN);
        box(c, 5, 2, 1, 1, INK);
        box(c, 8, 2, 1, 1, INK);
        int frame = ms / 50;
        int mouth = frame < MOUTH[scene].length() ? MOUTH[scene].charAt(frame) - '0' : 0;
        if (mouth > 0) {
            paint.setColor(INK);
            c.drawRect(6, 3.35f, 8, 3.6f + mouth * .34f, paint);
        }
        if (scene == 2 || scene == 0) {
            box(c, 4, 3, 1, 1, 0xffffba85);
            box(c, 9, 3, 1, 1, 0xffffba85);
        }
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
        } else if (scene == 2 && slide > 35) {
            // Both hands wrap around the left stem of the R.
            box(c, 1, 6, 2, 4, SHADE);
            box(c, 2, 9, 11, 2, SHADE);
            box(c, 2, 8, 8, 2, GREEN);
            box(c, 10, 8, 4, 2, GREEN);
            box(c, 11, 5, 3, 2, GREEN);
            box(c, 13, 4, 2, 2, SHADE);
            box(c, 13, 8, 2, 2, SHADE);
            int y = -4 - ((ms / 180) % 3);
            box(c, 10, y, 1, 1, 0xffffa2a6);
            box(c, 12, y, 1, 1, 0xffffa2a6);
            box(c, 10, y + 1, 3, 1, 0xffffa2a6);
            box(c, 11, y + 2, 1, 1, 0xffffa2a6);
        } else box(c, 0, 6, 2, 4, GREEN);
        if (scene != 2 || slide <= 35) box(c, 12, 6, 2, 4, GREEN);
        c.restore();
    }
}
