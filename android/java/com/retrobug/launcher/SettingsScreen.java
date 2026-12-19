// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// RetroBug's own settings, as Holo preference rows. Tapping the version seven times turns on the Developer tools — the engine self-test,
// reports and the diagnostic run modes — kept out of a player's way, the way Android keeps its own.
package com.retrobug.launcher;

import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.CompoundButton;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

final class SettingsScreen extends LinearLayout {
    interface Host {
        void checkUpdates();
        void back();
        void openDeveloper();
        /** The accent changed: the screens are rebuilt in it. */
        void restyle();
        void musicChanged();
    }

    static final String[] SHOW = {"both", "installed", "added"};
    static final String[] SHOW_LABELS = {"All games", "Installed", "Added APKs"};
    private static final String OVERLAY = "performance_overlay";

    static String libraryShows(Context c) {
        String s = prefs(c).getString("show", "both");
        for (String k : SHOW) if (k.equals(s)) return s;
        return "both";
    }

    static boolean developer(Context c) { return prefs(c).getBoolean("developer", false); }

    static boolean performanceOverlay(Context c) { return prefs(c).getBoolean(OVERLAY, false); }

    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences("ui", Context.MODE_PRIVATE); }

    static boolean musicEnabled(Context c) { return prefs(c).getBoolean("menu_music", true); }

    static Switch toggle(Context c, String label, boolean checked) {
        Switch control = new Switch(new android.view.ContextThemeWrapper(c, android.R.style.Theme_Material));
        control.setText(label);
        control.setTextColor(HoloTheme.TEXT);
        control.setTextSize(17);
        int pad = HoloTheme.dp(c, 18);
        control.setPadding(pad, 0, pad, 0);
        control.setMinimumHeight(HoloTheme.dp(c, 54));
        control.setSwitchPadding(HoloTheme.dp(c, 8));
        control.setBackground(HoloTheme.card(c));
        int[][] states = {{android.R.attr.state_checked}, {}};
        control.setThumbTintList(new android.content.res.ColorStateList(states,
                new int[]{HoloTheme.accent(c), HoloTheme.TEXT_2}));
        control.setTrackTintList(new android.content.res.ColorStateList(states,
                new int[]{HoloTheme.pressed(c), HoloTheme.DIVIDER}));
        control.setChecked(checked);
        return control;
    }

    private final Host host;
    private int taps = 0;

    SettingsScreen(final Context c, final Host host) {
        super(c);
        this.host = host;
        setOrientation(VERTICAL);
        setBackground(HoloTheme.background());
        TextView done = HoloTheme.barAction(c, "Done");
        done.setOnClickListener(new OnClickListener() {
            @Override public void onClick(View v) { host.back(); }
        });
        addView(HoloTheme.actionBar(c, "Settings", done));
        LinearLayout list = new LinearLayout(c);
        list.setOrientation(VERTICAL);
        ScrollView scroll = new ScrollView(c);
        int inset = HoloTheme.dp(c, 12);
        list.setPadding(inset, 0, inset, inset);
        scroll.addView(list);
        addView(scroll, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));

        list.addView(header(c, "Personalise"));
        list.addView(themes(c));
        TextView hint = HoloTheme.text(c, "Hold the KitKat or Oreo banner for a surprise.",
                13, HoloTheme.TEXT_2, HoloTheme.MEDIUM);
        hint.setGravity(Gravity.CENTER);
        hint.setPadding(0, HoloTheme.dp(c, 6), 0, HoloTheme.dp(c, 8));
        list.addView(hint);
        int accentIndex = HoloTheme.accentIndex(c);
        final TextView accentValue = value(c, accentIndex == 1 ? HoloTheme.theme.accentName
                : HoloTheme.ACCENT_NAMES[accentIndex]);
        list.addView(row(c, "Accent colour", "Tap to change the highlight colour", accentValue,
                new OnClickListener() {
                    @Override public void onClick(View v) {
                        int next = (HoloTheme.accentIndex(c) + 1) % HoloTheme.ACCENTS.length;
                        HoloTheme.setAccentIndex(c, next);
                        host.restyle();
                    }
                }));
        Switch music = toggle(c, "Menu music", musicEnabled(c));
        music.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override public void onCheckedChanged(CompoundButton button, boolean enabled) {
                prefs(c).edit().putBoolean("menu_music", enabled).apply();
                host.musicChanged();
            }
        });
        list.addView(music);
        TextView help = HoloTheme.text(c, "Stops when you open a game or leave RetroBug.",
                13, HoloTheme.TEXT_2, HoloTheme.REGULAR);
        int padding = HoloTheme.dp(c, 10);
        help.setPadding(padding, padding, padding, 0);
        list.addView(help);
        list.addView(header(c, "Library"));
        final TextView showValue = value(c, SHOW_LABELS[indexOf(libraryShows(c))]);
        list.addView(row(c, "Show in library", null, showValue, new OnClickListener() {
            @Override public void onClick(View v) {
                int next = (indexOf(libraryShows(c)) + 1) % SHOW.length;
                prefs(c).edit().putString("show", SHOW[next]).apply();
                showValue.setText(SHOW_LABELS[next]);
            }
        }));
        list.addView(header(c, "Gameplay"));
        Switch overlay = toggle(c, "Performance overlay", performanceOverlay(c));
        overlay.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override public void onCheckedChanged(CompoundButton button, boolean enabled) {
                prefs(c).edit().putBoolean(OVERLAY, enabled).apply();
            }
        });
        list.addView(overlay, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        TextView overlayHelp = HoloTheme.text(c,
                "Shows FPS, translation speed and CPU mode in supported games. Restart the game to apply.",
                13, HoloTheme.TEXT_2, HoloTheme.REGULAR);
        overlayHelp.setPadding(padding, padding, padding, HoloTheme.dp(c, 8));
        list.addView(overlayHelp);

        list.addView(header(c, "About"));
        list.addView(row(c, "Check for updates", "Check GitHub for the latest stable release.", null,
                new OnClickListener() { @Override public void onClick(View v) { host.checkUpdates(); } }));
        list.addView(row(c, "RetroBug", "Play classic 32-bit Android games on a 64-bit phone or tablet.", null, null));
        String version = "1";
        try {
            version = c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionName;
        } catch (Exception ignored) {
            // the default stands
        }
        final String v = version;
        list.addView(row(c, "Version", v + " · runtime " + ApkRepackager.RUNTIME_STAMP, null, new OnClickListener() {
            @Override public void onClick(View view) {
                if (developer(c)) {
                    Toast.makeText(c, "Developer tools are already on", Toast.LENGTH_SHORT).show();
                    return;
                }
                taps++;
                if (taps >= 7) {
                    prefs(c).edit().putBoolean("developer", true).apply();
                    Toast.makeText(c, "Developer tools are on", Toast.LENGTH_SHORT).show();
                    host.back();
                } else if (taps >= 4) {
                    Toast.makeText(c, (7 - taps) + " more to turn on developer tools", Toast.LENGTH_SHORT).show();
                }
            }
        }));
        list.addView(header(c, "Community & support"));
        list.addView(link(c, "Discord", "Join Yebot Studios", "https://discord.gg/hPefjfkkVs"));
        list.addView(link(c, "GitHub", "Browse source code and report issues", "https://github.com/Yebot32/Retro-bug"));
        list.addView(link(c, "YouTube", "Watch Yebot32’s videos", "https://www.youtube.com/@Yebot32"));
        list.addView(link(c, "PayPal", "Support development", "https://www.paypal.com/paypalme/Yebot32"));
        if (developer(c)) {
            list.addView(header(c, "Developer"));
            list.addView(row(c, "Developer tools", "Engine self-test, reports and the diagnostic run modes", null,
                    new OnClickListener() {
                        @Override public void onClick(View view) { host.openDeveloper(); }
                    }));
            list.addView(row(c, "Turn off developer tools", null, null, new OnClickListener() {
                @Override public void onClick(View view) {
                    prefs(c).edit().putBoolean("developer", false).apply();
                    host.restyle();
                }
            }));
        }
    }

    private View themes(final Context c) {
        LinearLayout choices = new LinearLayout(c);
        int gap = HoloTheme.dp(c, 6);
        choices.setPadding(0, 0, 0, gap);
        for (final LauncherTheme theme : LauncherTheme.values()) {
            boolean selected = theme == HoloTheme.theme;
            LinearLayout tile = new LinearLayout(c);
            tile.setOrientation(VERTICAL);
            tile.setGravity(Gravity.CENTER);
            tile.setSelected(selected);
            tile.setFocusable(true);
            tile.setContentDescription(theme.label + " theme");
            tile.setPadding(gap, gap, gap, gap);
            tile.setBackground(HoloTheme.card(c));
            android.widget.ImageView preview = new android.widget.ImageView(c) {
                @Override protected void onSizeChanged(int w, int h, int oldW, int oldH) {
                    super.onSizeChanged(w, h, oldW, oldH);
                    if (w == 0 || h == 0 || getDrawable() == null) return;
                    // Keep the sun or moon in view even on narrow cards.
                    float width = getDrawable().getIntrinsicWidth();
                    float height = getDrawable().getIntrinsicHeight();
                    float scale = Math.max(w / width, h / height);
                    android.graphics.Matrix m = new android.graphics.Matrix();
                    m.setScale(scale, scale);
                    m.postTranslate(Math.min(0, Math.max(w - width * scale, w * .64f - width * scale * .85f)),
                            (h - height * scale) * .25f);
                    setImageMatrix(m);
                }
            };
            preview.setImageBitmap(BannerArt.landscape(c, theme));
            preview.setScaleType(android.widget.ImageView.ScaleType.MATRIX);
            preview.setBackground(HoloTheme.rect(theme.bg, 10, c));
            preview.setClipToOutline(true);
            tile.addView(preview, new LayoutParams(LayoutParams.MATCH_PARENT, HoloTheme.dp(c, 50)));
            TextView title = HoloTheme.text(c, theme.label, 14,
                    selected ? HoloTheme.accent(c) : HoloTheme.TEXT, HoloTheme.MEDIUM);
            title.setPadding(0, gap, 0, 0);
            title.setGravity(Gravity.CENTER);
            tile.addView(title);
            tile.setOnClickListener(new OnClickListener() {
                @Override public void onClick(View v) {
                    if (HoloTheme.theme == theme) return;
                    HoloTheme.select(c, theme);
                    host.restyle();
                }
            });
            LayoutParams params = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
            if (choices.getChildCount() > 0) params.leftMargin = gap;
            choices.addView(tile, params);
        }
        return choices;
    }

    private static int indexOf(String show) {
        for (int i = 0; i < SHOW.length; i++) if (SHOW[i].equals(show)) return i;
        return 0;
    }

    private static View header(Context c, String title) {
        TextView t = HoloTheme.text(c, title, 16, HoloTheme.accent(c), HoloTheme.MEDIUM);
        t.setPadding(HoloTheme.dp(c, 8), HoloTheme.dp(c, 20), 0, HoloTheme.dp(c, 8));
        return t;
    }

    private static TextView value(Context c, String s) {
        TextView v = HoloTheme.text(c, s, 15, HoloTheme.accent(c), HoloTheme.MEDIUM);
        v.setPadding(HoloTheme.dp(c, 16), 0, 0, 0);
        return v;
    }

    private static View link(Context c, String title, String subtitle, String url) {
        return row(c, title, subtitle, value(c, "↗"), new OnClickListener() {
            @Override public void onClick(View view) {
                try {
                    c.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
                } catch (ActivityNotFoundException e) {
                    Toast.makeText(c, "No app can open this link", Toast.LENGTH_SHORT).show();
                }
            }
        });
    }

    private static View row(Context c, String title, String sub, TextView value, OnClickListener click) {
        LinearLayout r = new LinearLayout(c);
        r.setOrientation(HORIZONTAL);
        LayoutParams rowParams = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        rowParams.bottomMargin = HoloTheme.dp(c, 4);
        r.setLayoutParams(rowParams);
        r.setBackground(HoloTheme.rect(HoloTheme.PANEL, 16, c));
        r.setGravity(Gravity.CENTER_VERTICAL);
        int p = HoloTheme.dp(c, 20);
        r.setPadding(p, HoloTheme.dp(c, 14), p, HoloTheme.dp(c, 14));
        LinearLayout texts = new LinearLayout(c);
        texts.setOrientation(VERTICAL);
        texts.addView(HoloTheme.text(c, title, 17, HoloTheme.TEXT, HoloTheme.REGULAR));
        if (sub != null) texts.addView(HoloTheme.text(c, sub, 13, HoloTheme.TEXT_2, HoloTheme.REGULAR));
        r.addView(texts, new LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        if (value != null) r.addView(value);
        if (click != null) {
            r.setBackground(HoloTheme.card(c));
            r.setFocusable(true);
            r.setOnClickListener(click);
        }
        return r;
    }
}
