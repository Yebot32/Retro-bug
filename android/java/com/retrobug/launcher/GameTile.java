// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// One game in the library grid, app-drawer style: its own icon, its name, and a small badge saying what a tap does.
// While the game is being made playable, a ring turns over the icon.
package com.retrobug.launcher;

import android.content.Context;
import android.graphics.Bitmap;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

final class GameTile extends LinearLayout {
    private final ImageView icon;
    private final ProgressBar ring;
    private final TextView name, badge;
    Game game;
    private int lastAccent;
    private static final java.util.regex.Pattern WORD_BREAK =
            java.util.regex.Pattern.compile("(?<=[a-z])(?=[A-Z])");

    GameTile(Context c) {
        super(c);
        setOrientation(VERTICAL);
        setGravity(Gravity.CENTER_HORIZONTAL);
        int pad = HoloTheme.dp(c, 8);
        setPadding(pad, HoloTheme.dp(c, 14), pad, HoloTheme.dp(c, 12));

        FrameLayout art = new FrameLayout(c);
        icon = new ImageView(c);
        icon.setScaleType(ImageView.ScaleType.FIT_CENTER);
        int size = HoloTheme.dp(c, 72);
        art.addView(icon, new FrameLayout.LayoutParams(size, size, Gravity.CENTER));
        ring = new ProgressBar(c, null, android.R.attr.progressBarStyleLarge);
        ring.setIndeterminate(true);
        ring.setVisibility(GONE);
        art.addView(ring, new FrameLayout.LayoutParams(size, size, Gravity.CENTER));
        addView(art, new LayoutParams(size, size));
        name = HoloTheme.text(c, "", 14, HoloTheme.TEXT, HoloTheme.REGULAR);
        name.setGravity(Gravity.CENTER);
        name.setLines(2);
        name.setEllipsize(TextUtils.TruncateAt.END);
        LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        lp.topMargin = HoloTheme.dp(c, 8);
        addView(name, lp);
        badge = HoloTheme.text(c, "", 13, HoloTheme.TEXT_3, HoloTheme.MEDIUM);
        badge.setGravity(Gravity.CENTER);
        badge.setMinLines(1);
        addView(badge, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
    }

    private LauncherTheme boundTheme;

    void bind(Game g) {
        if (game != g) name.setText(WORD_BREAK.matcher(g.label).replaceAll("\u200B"));
        game = g;
        int accent = HoloTheme.accent(getContext());
        if (accent != lastAccent || boundTheme != HoloTheme.theme) {
            boundTheme = HoloTheme.theme;
            setElevation(HoloTheme.theme == LauncherTheme.OREO ? HoloTheme.dp(getContext(), 2) : 0);
            name.setTextColor(HoloTheme.TEXT);
            setBackground(HoloTheme.card(getContext()));
            lastAccent = accent;
        }
        update();
    }

    void setIcon(Bitmap b) {
        if (b != null) icon.setImageBitmap(b);
        else icon.setImageResource(android.R.drawable.sym_def_app_icon);
    }

    /** Re-reads the game's state into the badge and the ring. */
    void update() {
        Context c = getContext();
        ring.setVisibility(game.state == Game.State.CONVERTING ? VISIBLE : GONE);
        icon.setAlpha(game.state == Game.State.CONVERTING ? 0.35f : 1f);
        switch (game.state) {
            case READY:
                badge.setText("▶  Play");
                badge.setTextColor(HoloTheme.accent(c));
                break;
            case CONVERTING:
                badge.setText("Getting ready");
                badge.setTextColor(HoloTheme.TEXT_2);
                break;
            case UNREADABLE:
                badge.setText(game.why != null ? "Can't play here" : "Can't read this file");
                badge.setTextColor(HoloTheme.theme == LauncherTheme.OREO ? 0xffb00020 : 0xFFFFAB9B);
                break;
            default:
                badge.setText("Set up");
                badge.setTextColor(HoloTheme.TEXT_3);
                break;
        }
    }
}
