// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.media.MediaPlayer;
import android.net.Uri;
import android.util.Log;

/** One playback session at a time. All callbacks run on the activity's main thread. */
final class MenuMusic implements AudioManager.OnAudioFocusChangeListener,
        MediaPlayer.OnPreparedListener, MediaPlayer.OnErrorListener {
    private final Context context;
    private final AudioManager audio;
    private final AudioAttributes attributes = new AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_GAME).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build();
    private final AudioFocusRequest focus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
            .setAudioAttributes(attributes).setWillPauseWhenDucked(true).setOnAudioFocusChangeListener(this).build();
    private MediaPlayer player;
    private boolean focused;
    private int position;
    private boolean speaking;

    void setSpeaking(boolean active) {
        speaking = active;
        if (focused && player != null) {
            float level = speaking ? 0.16f : 0.65f;
            player.setVolume(level, level);
        }
    }

    MenuMusic(Context context) {
        this.context = context.getApplicationContext();
        audio = this.context.getSystemService(AudioManager.class);
    }

    void start() {
        if (player != null || audio == null || audio.isMusicActive()) return;
        try {
            player = new MediaPlayer();
            player.setAudioAttributes(attributes);
            player.setOnPreparedListener(this);
            player.setOnErrorListener(this);
            player.setDataSource(context, Uri.parse("android.resource://" + context.getPackageName() + "/raw/firefly"));
            player.prepareAsync();
        } catch (java.io.IOException | RuntimeException error) {
            Log.w("RetroBug", "Menu music unavailable", error);
            stop();
        }
    }

    @Override public void onPrepared(MediaPlayer ready) {
        if (ready != player) return;
        try {
            if (audio.isMusicActive() || audio.requestAudioFocus(focus) != AudioManager.AUDIOFOCUS_REQUEST_GRANTED) {
                stop();
                return;
            }
            focused = true;
            ready.setLooping(true);
            setSpeaking(speaking);
            if (position > 0) ready.seekTo(position);
            ready.start();
        } catch (RuntimeException error) {
            Log.w("RetroBug", "Menu playback failed", error);
            stop();
        }
    }

    @Override public boolean onError(MediaPlayer failed, int what, int extra) {
        if (failed == player) stop();
        return true;
    }

    @Override public void onAudioFocusChange(int change) {
        if (!focused || player == null) return;
        if (change == AudioManager.AUDIOFOCUS_LOSS) stop();
        else if (change == AudioManager.AUDIOFOCUS_GAIN) player.start();
        else player.pause();
    }

    void stop() {
        MediaPlayer old = player;
        player = null;
        if (old == null) return;
        if (focused) {
            focused = false;
            try {
                position = old.getCurrentPosition();
            } catch (IllegalStateException ignored) {
                position = 0;
            }
            audio.abandonAudioFocusRequest(focus);
        }
        old.release();
    }
}
