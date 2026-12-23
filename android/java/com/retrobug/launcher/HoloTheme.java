// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
// Shared launcher palette and native launcher controls.
package com.retrobug.launcher;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

final class HoloTheme {
    private HoloTheme() {}

    // Views read the current palette on the UI thread. Rebind the cached library in place.
    static LauncherTheme theme = LauncherTheme.DUSK;
    static int BG, PANEL, PANEL_RAISED, DIVIDER, TEXT, TEXT_2, TEXT_3;
    static { apply(theme); }

    private static void apply(LauncherTheme t) {
        theme = t;
        BG = t.bg;
        PANEL = t.panel;
        PANEL_RAISED = t.raised;
        DIVIDER = t.divider;
        TEXT = t.text;
        TEXT_2 = t.secondary;
        TEXT_3 = t.hint;
    }

    static void load(Context c) { apply(LauncherTheme.from(prefs(c).getString("theme", ""))); }

    static void select(Context c, LauncherTheme t) {
        prefs(c).edit().putString("theme", t.name()).apply();
        apply(t);
    }

    static Drawable background() {
        return theme == LauncherTheme.DUSK ? new ColorDrawable(BG) :
                new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, new int[]{BG, theme == LauncherTheme.KITKAT ? 0xff501b29 : 0xff162b50, theme.bottom});
    }

    static final int[] ACCENTS = {0xFF8AD9FF, 0xFFB9E98A, 0xFFFFC58F, 0xFFD0B3FF};
    static final String[] ACCENT_NAMES = {"Sky", "Mint", "Peach", "Lilac"};

    static final Typeface LIGHT = Typeface.create("sans-serif", Typeface.NORMAL);
    static final Typeface REGULAR = Typeface.create("sans-serif", Typeface.NORMAL);
    static final Typeface MEDIUM = Typeface.create("sans-serif-medium", Typeface.NORMAL);
    static final Typeface CONDENSED = Typeface.create("sans-serif-condensed", Typeface.NORMAL);

    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences("ui", Context.MODE_PRIVATE); }

    static int accentIndex(Context c) {
        int i = prefs(c).getInt(theme.accentKey(), 1);
        return i >= 0 && i < ACCENTS.length ? i : 1;
    }

    static void setAccentIndex(Context c, int i) { prefs(c).edit().putInt(theme.accentKey(), i).apply(); }

    static int accent(Context c) {
        int i = accentIndex(c);
        return i == 1 ? theme.accent : ACCENTS[i];
    }

    /** The accent at Holo's pressed-highlight alpha (40 %). */
    static int pressed(Context c) { return (accent(c) & 0x00FFFFFF) | 0x66000000; }

    static int dp(Context c, float v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, c.getResources().getDisplayMetrics());
    }

    static Drawable panel() { return new ColorDrawable(PANEL); }

    /** A grid tile or list row: transparent at rest, the accent highlight while pressed or focused. */
    static Drawable tile(Context c) {
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[] {android.R.attr.state_pressed}, new ColorDrawable(pressed(c)));
        s.addState(new int[] {android.R.attr.state_focused}, new ColorDrawable((accent(c) & 0x00FFFFFF) | 0x33000000));
        s.addState(new int[] {}, new ColorDrawable(Color.TRANSPARENT));
        return s;
    }

    static Drawable card(Context c) {
        StateListDrawable s = new StateListDrawable();
        GradientDrawable active = rect(PANEL_RAISED, 16, c);
        active.setStroke(dp(c, 2), accent(c));
        s.addState(new int[] {android.R.attr.state_pressed}, active);
        s.addState(new int[] {android.R.attr.state_selected}, active);
        s.addState(new int[] {android.R.attr.state_focused}, active);
        GradientDrawable surface = rect(PANEL, 16, c);
        if (theme != LauncherTheme.DUSK) {
            boolean kit = theme == LauncherTheme.KITKAT;
            surface.setOrientation(GradientDrawable.Orientation.TOP_BOTTOM);
            surface.setColors(kit ? new int[]{0xff783e35,0xff51282a}
                    : new int[]{0xff36384c,0xff202338});
            // The layer under the card: Oreo cream, or KitKat wafer.
            GradientDrawable filling = rect(kit ? 0xffdc9e5c : 0xffeee6d6, 16, c);
            android.graphics.drawable.LayerDrawable layers = new android.graphics.drawable.LayerDrawable(
                    new Drawable[]{filling, surface});
            layers.setLayerInset(0, dp(c,1), 0, dp(c,1), 0);
            layers.setLayerInset(1, 0, 0, 0, dp(c,4));
            s.addState(new int[]{}, layers);
        } else s.addState(new int[]{}, surface);
        return s;
    }

    /** The search box. The candy skins outline it, or it disappears into their gradients. */
    static Drawable field(Context c) {
        GradientDrawable g = rect(theme == LauncherTheme.DUSK ? PANEL_RAISED : PANEL, 24, c);
        if (theme != LauncherTheme.DUSK) g.setStroke(dp(c, 2), DIVIDER);
        else g.setCornerRadius(dp(c, 14));
        return g;
    }

    static Drawable button(Context c, boolean primary) {
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[] {android.R.attr.state_pressed}, rect(primary ? darken(accent(c)) : PANEL, 12, c));
        s.addState(new int[] {-android.R.attr.state_enabled}, rect(PANEL, 12, c));
        GradientDrawable focus = rect(primary ? accent(c) : PANEL_RAISED, 12, c);
        focus.setStroke(dp(c, 3), primary ? TEXT : accent(c));
        s.addState(new int[] {android.R.attr.state_focused}, focus);
        s.addState(new int[] {}, rect(primary ? accent(c) : PANEL_RAISED, 12, c));
        return s;
    }

    static TextView text(Context c, String s, float sp, int color, Typeface tf) {
        TextView v = new TextView(c);
        v.setText(s);
        v.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        v.setTextColor(color);
        v.setTypeface(tf);
        return v;
    }

    static TextView buttonView(Context c, String label, boolean primary) {
        TextView b = text(c, label, 16, primary ? 0xFF0B2A36 : TEXT, MEDIUM);
        b.setTextColor(new android.content.res.ColorStateList(
                new int[][] {{-android.R.attr.state_enabled}, {}},
                new int[] {TEXT_3, primary ? onAccent() : TEXT}));
        b.setGravity(Gravity.CENTER);
        b.setMinimumHeight(dp(c, 48));

        b.setBackground(button(c, primary));
        b.setPadding(dp(c, 14), dp(c, 12), dp(c, 14), dp(c, 12));
        b.setClickable(true);
        b.setFocusable(true);
        return b;
    }

    static LinearLayout actionBar(Context c, String title, View... actions) {
        LinearLayout bar = new LinearLayout(c);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setPadding(dp(c, 16), 0, dp(c, 8), dp(c, 3));
        bar.setBackgroundColor(BG);
        bar.setMinimumHeight(dp(c, 56));
        TextView t = text(c, title, 21, TEXT, REGULAR);
        bar.addView(t, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        for (View a : actions) bar.addView(a);
        return bar;
    }

    static TextView barAction(Context c, String label) {
        TextView a = text(c, label, 14, accent(c), MEDIUM);
        a.setMinimumHeight(dp(c, 48));
        a.setFocusable(true);
        a.setGravity(Gravity.CENTER);
        a.setPadding(dp(c, 14), dp(c, 14), dp(c, 14), dp(c, 14));
        a.setBackground(tile(c));
        a.setClickable(true);
        return a;
    }

    static GradientDrawable rect(int color, float radiusDp, Context c) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(color);
        g.setCornerRadius(dp(c, radiusDp));
        return g;
    }

    static int darken(int color) {
        int r = (color >> 16) & 0xFF, g = (color >> 8) & 0xFF, b = color & 0xFF;
        return 0xFF000000 | ((r * 3 / 4) << 16) | ((g * 3 / 4) << 8) | (b * 3 / 4);
    }

    static int onAccent() {
        return 0xff141528;
    }
}
