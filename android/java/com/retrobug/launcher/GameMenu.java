// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// A game's menu, opened by a long press on its tile. The header is the game's page: its best artwork from inside the
// APK, dimmed and softened, with the icon, title and the one action a tap would take. Below it, three tabs.
// Settings includes mods and patches. Data handles saves and OBBs. Delete only affects RetroBug's files.
package com.retrobug.launcher;

import android.app.AlertDialog;
import android.app.Dialog;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.drawable.ColorDrawable;
import android.net.Uri;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.CompoundButton;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.util.Set;
import java.util.function.Consumer;

final class GameMenu {
    private static final String[] TABS = {"Settings", "Data", "Delete"};
    private static final int DATA_TAB = 1;
    private int current = 0;
    /** The Data tab's line for work in progress (an OBB copy, an export), shown until the tab is rebuilt. */
    private String busy;
    private TextView busyView;
    private static final int[] TARGETS = {35, 33, 28, 24};

    private final Context c;
    private final Game game;
    private final LibraryScreen library;
    private final GameSettingsStore store;
    private final GameSettings settings;
    private final Dialog dialog;
    private final FrameLayout content;
    private final ScrollView detailPanel;
    private TextView more;
    private final android.content.ComponentCallbacks configCallbacks;
    private TextView details;
    private final TextView[] tabViews = new TextView[TABS.length];

    static void show(Context c, Game g, ArtCache art, GameSettingsStore store, LibraryScreen library) {
        new GameMenu(c, g, art, store, library).dialog.show();
    }

    private GameMenu(Context c, Game g, ArtCache art, GameSettingsStore store, LibraryScreen library) {
        this.c = c;
        this.game = g;
        this.library = library;
        this.store = store;
        this.settings = store.get(g.packageName);
        dialog = new Dialog(c, android.R.style.Theme_Material_Dialog_NoActionBar);
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);
        LinearLayout root = new LinearLayout(c);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackground(HoloTheme.rect(HoloTheme.BG, 24, c));
        root.setClipToOutline(true);
        root.addView(header(art), new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        details = HoloTheme.text(c, "", 13, HoloTheme.TEXT_2, android.graphics.Typeface.MONOSPACE);
        int dp16 = HoloTheme.dp(c, 16);
        details.setPadding(HoloTheme.dp(c, 20), dp16, HoloTheme.dp(c, 20), dp16);
        details.setBackgroundColor(HoloTheme.BG);

        details.setTextIsSelectable(true);

        root.addView(tabs());
        content = new FrameLayout(c);
        root.addView(content, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        detailPanel = new ScrollView(c);
        detailPanel.addView(details);
        detailPanel.setVisibility(View.GONE);
        root.addView(detailPanel, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        dialog.setContentView(root);
        select(0);
        applyWindowSize();
        // The panel is sized from the display, so a rotation has to redo it: the menu used to keep its portrait size
        // and be clipped in landscape (C13). The callback is dropped when the dialog closes.
        configCallbacks = new android.content.ComponentCallbacks() {
            @Override public void onConfigurationChanged(android.content.res.Configuration newConfig) { applyWindowSize(); }
            @Override public void onLowMemory() { }
        };
        c.getApplicationContext().registerComponentCallbacks(configCallbacks);
        dialog.setOnDismissListener(new DialogInterface.OnDismissListener() {
            @Override public void onDismiss(DialogInterface d) {
                c.getApplicationContext().unregisterComponentCallbacks(configCallbacks);
            }
        });
    }

    private void applyWindowSize() {
        Window w = dialog.getWindow();
        if (w == null) return;
        w.setBackgroundDrawable(new ColorDrawable(android.graphics.Color.TRANSPARENT));
        int sw = c.getResources().getDisplayMetrics().widthPixels, sh = c.getResources().getDisplayMetrics().heightPixels;
        w.setLayout(Math.min((int) (sw * 0.94f), HoloTheme.dp(c, 680)), (int) (sh * 0.90f));
    }

    // ------------------------------------------------------------------ header (the game's page)

    private View header(ArtCache art) {
        final LinearLayout col = new LinearLayout(c);
        final LinearLayout row = new LinearLayout(c);
        final LinearLayout buttons = new LinearLayout(c);
        col.setGravity(Gravity.CENTER_VERTICAL);
        FrameLayout h = new FrameLayout(c) {
            @Override protected void onMeasure(int width, int height) {
                // An APK backdrop can be thousands of pixels tall. Only the controls size the header.
                boolean compact = MeasureSpec.getSize(width) >= HoloTheme.dp(c, 560)
                        && MeasureSpec.getSize(height) < HoloTheme.dp(c, 420);
                col.setOrientation(compact ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
                LinearLayout.LayoutParams info = (LinearLayout.LayoutParams) row.getLayoutParams();
                info.width = compact ? 0 : LayoutParams.MATCH_PARENT;
                info.weight = compact ? 1 : 0;
                buttons.getLayoutParams().width = compact ? HoloTheme.dp(c, 234) : LayoutParams.MATCH_PARENT;
                row.setPaddingRelative(row.getPaddingStart(), row.getPaddingTop(), compact ? 0 : HoloTheme.dp(c, 16),
                        compact ? HoloTheme.dp(c, 10) : 0);
                col.measure(width, MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
                super.onMeasure(width, MeasureSpec.makeMeasureSpec(col.getMeasuredHeight(), MeasureSpec.EXACTLY));
            }
        };
        final ImageView backdrop = new ImageView(c);
        backdrop.setScaleType(ImageView.ScaleType.CENTER_CROP);
        backdrop.setBackgroundColor(0xFF000000);
        h.addView(backdrop, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        View shade = new View(c);
        shade.setBackground(new android.graphics.drawable.GradientDrawable(
                android.graphics.drawable.GradientDrawable.Orientation.TL_BR,
                new int[]{0xc51e203d, 0xdd28213d, HoloTheme.BG}));
        h.addView(shade, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        art.backdrop(game, new Consumer<Bitmap>() {
            @Override public void accept(Bitmap b) { if (b != null) backdrop.setImageBitmap(b); }  // softened by ArtCache
        });

        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        int p = HoloTheme.dp(c, 16);
        row.setPadding(p, HoloTheme.dp(c, 12), p, 0);
        final ImageView icon = new ImageView(c);
        art.icon(game, new Consumer<Bitmap>() {
            @Override public void accept(Bitmap b) {
                if (b != null) icon.setImageBitmap(b);
                else icon.setImageResource(android.R.drawable.sym_def_app_icon);
            }
        });
        int is = HoloTheme.dp(c, 56);
        row.addView(icon, new LinearLayout.LayoutParams(is, is));
        LinearLayout titles = new LinearLayout(c);
        titles.setOrientation(LinearLayout.VERTICAL);
        titles.setPadding(HoloTheme.dp(c, 16), 0, HoloTheme.dp(c, 12), 0);
        TextView name = HoloTheme.text(c, game.label.replaceAll("(?<=[a-z])(?=[A-Z])", "\u200B"), 20, HoloTheme.TEXT, HoloTheme.MEDIUM);
        name.setMaxLines(2);
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        titles.addView(name);
        titles.addView(HoloTheme.text(c, stateLine(), 13, HoloTheme.TEXT_2, HoloTheme.REGULAR));
        more = HoloTheme.buttonView(c, "Details", false);
        more.setPadding(HoloTheme.dp(c, 6), 0, HoloTheme.dp(c, 6), 0);
        more.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { toggleDetails(); }
        });

        row.addView(titles, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        TextView close = HoloTheme.barAction(c, "×");
        close.setTextSize(24);
        close.setPadding(0, 0, 0, 0);
        close.setContentDescription("Close game menu");
        close.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { dialog.dismiss(); }
        });
        row.addView(close, new LinearLayout.LayoutParams(HoloTheme.dp(c, 48), HoloTheme.dp(c, 48)));
        TextView action = HoloTheme.buttonView(c, actionLabel(), true);
        action.setEnabled(game.state != Game.State.CONVERTING && game.state != Game.State.UNREADABLE);
        action.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) {
                dialog.dismiss();
                // The menu can outlive a rescan. Use the live entry.
                Game current = library.current(game.key);
                library.tap(current != null ? current : game);
            }
        });
        col.setOrientation(LinearLayout.VERTICAL);
        col.addView(row);
        buttons.setPadding(p, HoloTheme.dp(c, 12), p, HoloTheme.dp(c, 8));
        buttons.addView(more, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f));
        LinearLayout.LayoutParams play = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.5f);
        play.leftMargin = HoloTheme.dp(c, 10);
        buttons.addView(action, play);
        col.addView(buttons);
        h.addView(col, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return h;
    }

    private void showDetails(boolean show) {
        detailPanel.setVisibility(show ? View.VISIBLE : View.GONE);
        content.setVisibility(show ? View.GONE : View.VISIBLE);
        more.setText(show ? "Back" : "Details");
        for (int i = 0; i < tabViews.length; i++) tabViews[i].setSelected(!show && current == i);
    }

    /** The Details fold: package, version, size, the 32-bit libraries, and the end of the last conversion report. */
    private void toggleDetails() {
        if (detailPanel.getVisibility() == View.VISIBLE) {
            showDetails(false);
            return;
        }
        details.setText("Reading…");
        showDetails(true);
        detailPanel.scrollTo(0, 0);
        final File reportDir = new File(c.getExternalFilesDir(null), "repack");
        new Thread(new Runnable() {  // the APK's zip directory can be large: read off the UI thread
            @Override public void run() {
                StringBuilder s = new StringBuilder();
                s.append("package   ").append(game.packageName).append('\n');
                s.append("version   ").append(game.versionCode).append('\n');
                s.append("size      ").append(game.apk.length() >> 20).append(" MB").append('\n');
                String source = game.copyOnly ? "installed RetroBug copy"
                        : game.installed ? "installed on this device" : "added APK";
                s.append("source    ").append(source).append('\n');
                try {
                    Set<String> abis = ApkScan.abis(game.apk);
                    s.append("libraries ").append(abis).append('\n');
                } catch (Exception e) {
                    s.append("libraries unreadable\n");
                }
                File report = new File(reportDir, game.copyPackage() + ".txt");
                if (report.isFile()) s.append("\nlast conversion\n").append(readTail(report, 1200));
                final String text = s.toString().trim();
                details.post(new Runnable() {
                    @Override public void run() { details.setText(text); }
                });
            }
        }, "rb-details").start();
    }

    private static String readTail(File f, int max) {
        try (java.io.RandomAccessFile r = new java.io.RandomAccessFile(f, "r")) {
            long start = Math.max(0, r.length() - max);
            r.seek(start);
            byte[] b = new byte[(int) (r.length() - start)];
            r.readFully(b);
            return new String(b, "UTF-8");
        } catch (Exception e) {
            return "";
        }
    }

    /**
     * A soft-focus backdrop without RenderScript: scaled to about 320 px wide, then three passes of a box blur in each
     * direction (close to a Gaussian); the image view scales it up with filtering.
     */
    static Bitmap soften(Bitmap b) {
        float k = Math.min(1f, 320f / Math.max(1, b.getWidth()));
        int w = Math.max(1, Math.round(b.getWidth() * k)), h = Math.max(1, Math.round(b.getHeight() * k));
        Bitmap small = Bitmap.createScaledBitmap(b, w, h, true).copy(Bitmap.Config.ARGB_8888, true);
        int[] px = new int[w * h], tmp = new int[w * h];
        small.getPixels(px, 0, w, 0, 0, w, h);
        for (int pass = 0; pass < 3; pass++) {
            boxBlur(px, tmp, w, h, 6, true);
            boxBlur(tmp, px, w, h, 6, false);
        }
        small.setPixels(px, 0, w, 0, 0, w, h);
        return small;
    }

    /** One box-blur pass of radius `r`, rows (`horizontal`) or columns, from `in` to `out`. */
    private static void boxBlur(int[] in, int[] out, int w, int h, int r, boolean horizontal) {
        int lines = horizontal ? h : w, len = horizontal ? w : h;
        for (int line = 0; line < lines; line++) {
            int ra = 0, rr = 0, rg = 0, rb = 0;
            for (int i = -r; i <= r; i++) {
                int p = in[index(line, Math.max(0, Math.min(len - 1, i)), w, horizontal)];
                ra += p >>> 24; rr += (p >> 16) & 0xFF; rg += (p >> 8) & 0xFF; rb += p & 0xFF;
            }
            int n = 2 * r + 1;
            for (int i = 0; i < len; i++) {
                out[index(line, i, w, horizontal)] = (ra / n) << 24 | (rr / n) << 16 | (rg / n) << 8 | (rb / n);
                int add = in[index(line, Math.min(len - 1, i + r + 1), w, horizontal)];
                int sub = in[index(line, Math.max(0, i - r), w, horizontal)];
                ra += (add >>> 24) - (sub >>> 24);
                rr += ((add >> 16) & 0xFF) - ((sub >> 16) & 0xFF);
                rg += ((add >> 8) & 0xFF) - ((sub >> 8) & 0xFF);
                rb += (add & 0xFF) - (sub & 0xFF);
            }
        }
    }

    private static int index(int line, int i, int w, boolean horizontal) {
        return horizontal ? line * w + i : i * w + line;
    }

    private String actionLabel() {
        switch (game.state) {
            case READY: return "▶  Play";
            case CONVERTING: return "Getting ready";
            default: return "Set up";
        }
    }

    private String stateLine() {
        switch (game.state) {
            case READY: return "Ready to play";
            case CONVERTING: return "Getting ready…";
            case UNREADABLE: return game.reason();
            default: return "Setup needed";
        }
    }

    // ------------------------------------------------------------------ tabs

    private View tabs() {
        LinearLayout bar = new LinearLayout(c);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        int gap = HoloTheme.dp(c, 6);
        bar.setPadding(gap, gap, gap, gap);
        for (int i = 0; i < TABS.length; i++) {
            final int k = i;
            TextView t = HoloTheme.text(c, TABS[i], 13, HoloTheme.TEXT_2, HoloTheme.MEDIUM);
            t.setFocusable(true);
            t.setMinimumHeight(HoloTheme.dp(c, 48));
            t.setGravity(Gravity.CENTER);
            t.setPadding(0, gap, 0, gap);
            int accent = i == TABS.length - 1 ? 0xffffaaa3 : HoloTheme.accent(c);
            t.setTextColor(new android.content.res.ColorStateList(
                    new int[][]{{android.R.attr.state_selected}, {}},
                    new int[]{accent, HoloTheme.TEXT_2}));
            android.graphics.drawable.StateListDrawable bg = new android.graphics.drawable.StateListDrawable();
            bg.addState(new int[]{android.R.attr.state_focused}, HoloTheme.card(c));
            bg.addState(new int[]{android.R.attr.state_selected}, HoloTheme.rect(HoloTheme.PANEL_RAISED, 14, c));
            bg.addState(new int[]{}, HoloTheme.tile(c));
            t.setBackground(bg);
            t.setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) { select(k); }
            });
            tabViews[i] = t;
            bar.addView(t, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        }
        return bar;
    }

    private void select(int k) {
        current = k;
        showDetails(false);
        content.removeAllViews();
        View v;
        switch (k) {
            case 0: v = settingsTab(); break;
            case DATA_TAB: v = dataTab(); break;
            default: v = deleteTab(); break;
        }
        content.addView(v);
    }

    // ------------------------------------------------------------------ Settings

    private boolean copyInstalled() {
        try {
            c.getPackageManager().getPackageInfo(game.copyPackage(), 0);
            return true;
        } catch (PackageManager.NameNotFoundException e) {
            return false;
        }
    }

    private View settingsTab() {
        LinearLayout list = list();
        final boolean copy = copyInstalled();
        if (copy) {
            String rebuildInfo = game.copyOnly ? "Add the original APK to rebuild this game."
                    : "Apply the current RetroBug runtime, Android target, mods, patches and aspect.";
            list.addView(row("Rebuild copy", rebuildInfo,
                    !game.copyOnly && game.state == Game.State.READY, new View.OnClickListener() {
                        @Override public void onClick(View v) {
                            Game current = library.current(game.key);
                            if (current != null && current.state == Game.State.READY) {
                                dialog.dismiss();
                                library.convert(current);
                            }
                        }
                    }));
        }
        list.addView(row("Permissions", copy ? "What this game is allowed to use, in Android's settings"
                : "Make the game playable first", copy, new View.OnClickListener() {
            @Override public void onClick(View v) { appInfo(); }
        }));
        if (!game.hasCode) {
            // No Java code of its own, so its copy cannot receive the CPU setting.
            String why = "This game has no Java code, so RetroBug can't pass this setting to it";
            list.addView(row("CPU mode", why, false, null));
        }
        final TextView[] cpuValue = new TextView[1];
        View cpu = valueRow("CPU mode", cpuText(), "Fast uses the JIT; Safe is slower and useful when a game misbehaves",
                cpuValue, new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        settings.cpu = settings.cpu.equals("fast") ? "safe" : "fast";
                        store.put(game.packageName, settings);
                        cpuValue[0].setText(cpuText());
                    }
                });
        if (game.hasCode) {
            list.addView(cpu);
            final TextView[] coreValue = new TextView[1];
            list.addView(valueRow("Guest CPU cores", coreText(),
                    "Auto uses the game profile. Try One to reduce stutter in games with many worker threads. "
                    + "Device reports the number of cores on your phone. Restart the game after changing this setting.",
                    coreValue, new View.OnClickListener() {
                        @Override public void onClick(View v) {
                            settings.cores = settings.cores.equals("auto") ? "one"
                                    : settings.cores.equals("one") ? "device" : "auto";
                            store.put(game.packageName, settings);
                            coreValue[0].setText(coreText());
                        }
                    }));
        }
        final TextView[] targetValue = new TextView[1];
        list.addView(valueRow("Android target", "Android " + version(settings.target),
                "Older targets avoid some newer Android rules. Rebuild the copy to apply a change.",
                targetValue, new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        int i = 0;
                        while (i < TARGETS.length && TARGETS[i] != settings.target) i++;
                        settings.target = TARGETS[(i + 1) % TARGETS.length];
                        store.put(game.packageName, settings);
                        targetValue[0].setText("Android " + version(settings.target));
                    }
                }));
        list.addView(row("Clear game data", copy ? "Opens the game's app info, where Storage has Android's own Clear storage"
                : "Make the game playable first", copy, new View.OnClickListener() {
            @Override public void onClick(View v) { appInfo(); }
        }));
        if (game.hasCode) {
            final TextView[] scaleValue = new TextView[1];
            list.addView(valueRow("Render scale", scaleText(), "Draws the game at fewer pixels and scales it up: smoother on "
                    + "heavy games, softer picture. Experimental: some games then take taps in the wrong place; set it "
                    + "back to Full if so. Takes effect the next time the game starts.", scaleValue,
                    new View.OnClickListener() {
                        @Override public void onClick(View v) {
                            settings.scale = settings.scale == 100 ? 75 : settings.scale == 75 ? 50 : 100;
                            store.put(game.packageName, settings);
                            scaleValue[0].setText(scaleText());
                        }
                    }));
        }
        final TextView[] padValue = new TextView[1];
        list.addView(valueRow("Controller", padText(), "Touch: sticks move a pointer, A taps or drags there, the d-pad "
                + "swipes, shoulder buttons hold the sides, B goes back. Game: the game reads the controller itself. "
                + "Takes effect the next time the game starts.", padValue, new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        settings.pad = settings.pad.equals("touch") ? "game" : "touch";
                        store.put(game.packageName, settings);
                        padValue[0].setText(padText());
                    }
                }));
        final TextView[] aspectValue = new TextView[1];
        list.addView(valueRow("Aspect", aspectText(), "Fit keeps the game's shape with black bars. Rebuild the copy to apply a change.",
                aspectValue, new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        settings.aspect = settings.aspect.equals("stretch") ? "fit169"
                                : settings.aspect.equals("fit169") ? "fit43" : "stretch";
                        store.put(game.packageName, settings);
                        aspectValue[0].setText(aspectText());
                    }
                }));
        list.addView(section("Mods and patches"));
        addModPicker(list);
        addPatchPicker(list);
        extras = list();
        list.addView(extras);
        refreshExtras();
        return scroll(list);
    }

    private String cpuText() { return settings.cpu.equals("safe") ? "Safe" : "Fast"; }

    private String coreText() {
        return settings.cores.equals("one") ? "One" : settings.cores.equals("device") ? "Device" : "Auto";
    }

    private String scaleText() { return settings.scale == 100 ? "Full" : settings.scale + " %"; }

    private String padText() { return settings.pad.equals("game") ? "Game" : "Touch"; }

    private String aspectText() {
        return settings.aspect.equals("fit169") ? "Fit 16:9" : settings.aspect.equals("fit43") ? "Fit 4:3" : "Stretch";
    }

    private static String version(int sdk) {
        switch (sdk) {
            case 24: return "7.0";
            case 28: return "9";
            case 33: return "13";
            case 35: return "15";
            default: return "API " + sdk;
        }
    }

    private void appInfo() {
        try {
            c.startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", game.copyPackage(), null))
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        } catch (Exception e) {
            Toast.makeText(c, "Couldn't open Android's settings for this game", Toast.LENGTH_SHORT).show();
        }
    }

    private LinearLayout extras;
    private int extrasRequest;

    // Read archives off the UI thread and refresh only the switches, keeping the scroll position.
    private void refreshExtras() {
        if (current != 0) return;
        final int request = ++extrasRequest;
        background(new Runnable() {
            @Override public void run() {
                final java.util.List<Mod> mods = ModStore.available(c, game.packageName);
                final java.util.List<Patch> patches = PatchStore.available(c, game);
                new android.os.Handler(android.os.Looper.getMainLooper()).post(new Runnable() {
                    @Override public void run() {
                        if (request != extrasRequest || current != 0) return;
                        extras.removeAllViews();
                        if (mods.isEmpty() && patches.isEmpty()) return;
                        extras.addView(row("Rebuild the copy to apply changes",
                                "Hold an imported item to remove it.", false, null));
                        addMods(extras, mods);
                        addPatches(extras, patches);
                    }
                });
            }
        });
    }

    private void addPatches(LinearLayout list, java.util.List<Patch> all) {
        for (final Patch p : all) {
            String last = PatchStore.lastResult(c, game, p.id);
            String sub = (p.description.isEmpty() ? "" : p.description + "\n")
                    + (p.versionCode >= 0 ? "Made for version " + p.versionCode + (p.versionCode == game.versionCode ? "" : " (this game is "
                    + game.versionCode + ")") + ". " : "")
                    + (last == null ? "" : "Last build: " + last + ". ") + (p.builtIn ? "Built in." : "Added by you; long press to remove.");
            View r = switchRow(p.title, sub.trim(), settings.hasPatch(p.id), new CompoundButton.OnCheckedChangeListener() {
                @Override public void onCheckedChanged(CompoundButton b, boolean on) {
                    java.util.List<String> ids = new java.util.ArrayList<>();
                    for (String s : settings.patches.split(",")) if (!s.isEmpty() && !s.equals(p.id)) ids.add(s);
                    if (on) ids.add(p.id);
                    settings.patches = GameSettings.ids(android.text.TextUtils.join(",", ids));
                    store.put(game.packageName, settings);
                }
            });
            if (!p.builtIn) {
                ((ViewGroup) r).getChildAt(0).setOnLongClickListener(new View.OnLongClickListener() {  // the row inside the divider wrapper
                    @Override public boolean onLongClick(View v) {
                        confirm("Remove this patch?", "\"" + p.title + "\" is removed from RetroBug. Rebuild the game's copy "
                                + "afterwards to take it out of the game.", "Remove", new Runnable() {
                            @Override public void run() {
                                PatchStore.remove(c, game, p);
                                refreshExtras();
                            }
                        });
                        return true;
                    }
                });
            }
            list.addView(r);
        }
    }

    private void addPatchPicker(LinearLayout list) {
        list.addView(row("Add a patch", "Choose a .rbpatch fix for this version of the game", true, new View.OnClickListener() {
            @Override public void onClick(View v) {
                Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
                library.pickFile(i, new Consumer<Uri>() {
                    @Override public void accept(Uri uri) {
                        String why = PatchStore.add(c, game, uri);
                        Toast.makeText(c, why == null ? "Patch added. Turn it on, then rebuild the game's copy." : why,
                                Toast.LENGTH_LONG).show();
                        refreshExtras();
                    }
                });
            }
        }));
    }

    private void addMods(LinearLayout list, java.util.List<Mod> all) {
        for (final Mod m : all) {
            String sub = (m.description.isEmpty() ? "" : m.description + "\n") + m.files().size() + " file(s), "
                    + Math.max(1, m.size() >> 20) + " MB. Long press to remove.";
            View r = switchRow(m.title, sub, ("," + settings.mods + ",").contains("," + m.id + ","),
                    new CompoundButton.OnCheckedChangeListener() {
                        @Override public void onCheckedChanged(CompoundButton b, boolean on) {
                            java.util.List<String> ids = new java.util.ArrayList<>();
                            for (String s : settings.mods.split(",")) if (!s.isEmpty() && !s.equals(m.id)) ids.add(s);
                            if (on) ids.add(m.id);
                            settings.mods = GameSettings.ids(android.text.TextUtils.join(",", ids));
                            store.put(game.packageName, settings);
                        }
                    });
            ((ViewGroup) r).getChildAt(0).setOnLongClickListener(new View.OnLongClickListener() {
                @Override public boolean onLongClick(View v) {
                    confirm("Remove this mod?", "\"" + m.title + "\" is deleted from RetroBug. Rebuild the game's copy "
                            + "afterwards to take it out of the game.", "Remove", new Runnable() {
                        @Override public void run() {
                            ModStore.remove(c, game, m);
                            refreshExtras();
                        }
                    });
                    return true;
                }
            });
            list.addView(r);
        }
    }

    private void addModPicker(LinearLayout list) {
        list.addView(row("Add a mod", "Choose a mod ZIP with new artwork, music or translations", true, new View.OnClickListener() {
            @Override public void onClick(View v) {
                Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip")
                        .putExtra(Intent.EXTRA_MIME_TYPES, new String[] {"application/zip", "application/octet-stream",
                                "application/x-zip-compressed"});
                library.pickFile(i, new Consumer<Uri>() {
                    @Override public void accept(final Uri uri) {
                        Toast.makeText(c, "Adding the mod…", Toast.LENGTH_SHORT).show();
                        background(new Runnable() {
                            @Override public void run() {
                                final String why = ModStore.add(c, game, uri);
                                content.post(new Runnable() {
                                    @Override public void run() {
                                        Toast.makeText(c, why == null ? "Mod added. Turn it on, then rebuild the game's copy."
                                                : why, Toast.LENGTH_LONG).show();
                                        refreshExtras();
                                    }
                                });
                            }
                        });
                    }
                });
            }
        }));
    }

    // ------------------------------------------------------------------ Data (OBB and saves)

    private View dataTab() {
        LinearLayout list = list();
        final boolean copy = copyInstalled();
        String result = c.getSharedPreferences("data-results", Context.MODE_PRIVATE).getString(game.packageName, null);
        if (result != null && busy == null) {
            list.addView(section("Last operation"));
            TextView message = HoloTheme.text(c, result, 15, HoloTheme.accent(c), HoloTheme.MEDIUM);
            message.setPadding(HoloTheme.dp(c, 20), HoloTheme.dp(c, 6), HoloTheme.dp(c, 20), HoloTheme.dp(c, 8));
            list.addView(message);
        }
        list.addView(section("Game data (OBB)"));
        if (busy != null) {
            // Live progress: only this line changes while a copy runs (a whole-tab rebuild per tick was too heavy).
            busyView = HoloTheme.text(c, busy, 15, HoloTheme.accent(c), HoloTheme.MEDIUM);
            busyView.setPadding(HoloTheme.dp(c, 20), HoloTheme.dp(c, 10), HoloTheme.dp(c, 20), HoloTheme.dp(c, 10));
            list.addView(busyView);
        } else {
            busyView = null;
        }
        java.util.List<File> src = ObbStore.sources(c, game), have = ObbStore.installed(game);
        boolean mine = ObbStore.added(c, game);
        String expected = ObbRules.requiredMainName(game.packageName, game.versionCode, game.copyPackage());
        boolean missingExpected = expected != null;
        if (missingExpected) {
            for (File file : have) {
                if (expected.equals(file.getName()) && file.length() > 0) {
                    missingExpected = false;
                    break;
                }
            }
        }
        String status;
        if (missingExpected) {
            boolean matchingSource = false;
            for (File file : src) {
                if (file.length() > 0 && expected.equals(ObbRules.copyName(file.getName(),
                        game.packageName, game.versionCode, game.copyPackage()))) {
                    matchingSource = true;
                    break;
                }
            }
            status = matchingSource ? "Ready to install " + expected : "Missing " + expected;
            if (!matchingSource && (!have.isEmpty() || !src.isEmpty())) {
                status += "\nThe available OBB has a different filename.";
            }
        } else if (!have.isEmpty() && ObbStore.upToDate(c, game)) {
            status = "Installed for RetroBug's copy · " + mb(ObbStore.size(have));
        } else if (!src.isEmpty()) {
            status = (mine ? "Your OBB file" : "The original game's OBB") + " (" + mb(ObbStore.size(src)) + ") · "
                    + (copy ? "not installed for the copy yet" : "installed when the game is made playable");
        } else {
            status = "If the game asks for extra data, add its OBB or game-data ZIP.";
        }
        list.addView(row("OBB", status, false, null));
        final boolean canAsk = copy && SaveClient.available(c, game);  // the copy writes its own OBB through its helper
        boolean upToDate = ObbStore.upToDate(c, game);
        list.addView(row("Install OBB", !copy ? "Make the game playable first"
                : !canAsk ? SaveClient.OLD_COPY
                : src.isEmpty() && have.isEmpty() ? "Add an OBB or game-data ZIP first"
                : upToDate && !have.isEmpty() ? "Already installed" : "Copies it into the folder RetroBug's copy reads",
                canAsk && !src.isEmpty() && busy == null && !upToDate,
                new View.OnClickListener() {
                    @Override public void onClick(View v) { installObb(); }
                }));
        String originalName = ObbRules.requiredMainName(game.packageName, game.versionCode, game.packageName);
        list.addView(row("Add game data", originalName == null
                ? "Pick an .obb, .zip, or .xapk containing the game's expansion"
                : "Pick " + originalName + " or an archive containing it",
                busy == null, new View.OnClickListener() {
                    @Override public void onClick(View v) { addObb(); }
                }));
        list.addView(row("Remove OBB", "From RetroBug's copy" + (mine ? ", with the file you added" : "")
                + ". The original game's OBB is never touched.", busy == null && (!have.isEmpty() || mine),
                new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        confirm("Remove the OBB?", "RetroBug's copy of " + game.label + " loses its OBB. The original "
                                + "game's OBB is not touched.", "Remove", new Runnable() {
                            @Override public void run() {
                                busyWith("Removing OBB…", "OBB removed", new java.util.concurrent.Callable<String>() {
                                    @Override public String call() { return ObbStore.remove(c, game); }
                                });
                            }
                        });
                    }
                }));

        list.addView(section("Saves"));
        // Checked before any picker opens: a copy made before saves existed has no helper to ask (a "Save as" first
        // would leave an empty .zip behind).
        boolean helper = copy && game.hasCode && SaveClient.available(c, game);
        boolean saves = helper;
        String why = !game.hasCode ? "This game has no Java code, so RetroBug can't reach its saves"
                : !copy ? "Make the game playable first"
                : !helper ? SaveClient.OLD_COPY : null;
        list.addView(row("Export saves", why != null ? why : "Backs up local game files. Cloud progress and data held by the original app are not included.",
                saves && busy == null, new View.OnClickListener() {
                    @Override public void onClick(View v) { exportSaves(); }
                }));
        list.addView(row("Import saves", why != null ? why : "Replaces the game's progress with a saved .zip. The current "
                + "progress is kept so you can undo.", saves && busy == null, new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        confirm("Import saves?", game.label + " closes if it is open, and its progress is replaced by the "
                                + "save you pick. The current progress is kept: Undo import brings it back.", "Pick a save",
                                new Runnable() {
                                    @Override public void run() { importSaves(); }
                                });
                    }
                }));
        final View undo = row("Undo import", "Puts back the progress from before the last import", false, null);
        list.addView(undo);
        if (saves && busy == null) {
            background(new Runnable() {
                @Override public void run() {
                    final Boolean can = SaveClient.hasUndo(c, game);
                    content.post(new Runnable() {
                        @Override public void run() {
                            if (current != DATA_TAB || undo.getParent() == null) return;
                            ViewGroup parent = (ViewGroup) undo.getParent();
                            int at = parent.indexOfChild(undo);
                            parent.removeView(undo);
                            if (!Boolean.TRUE.equals(can)) {
                                parent.addView(row("Undo import", can == null ? "Could not check for a backup. Reopen Data to retry."
                                        : "No previous import to undo", false, null), at);
                                return;
                            }
                            parent.addView(row("Undo import", "Puts back the progress from before the last import", true,
                                    new View.OnClickListener() {
                                        @Override public void onClick(View v) { undoImport(); }
                                    }), at);
                        }
                    });
                }
            });
        }
        return scroll(list);
    }

    private static String mb(long bytes) { return (bytes >> 20) + " MB"; }

    private View section(String title) {
        TextView t = HoloTheme.text(c, title, 14, HoloTheme.accent(c), HoloTheme.MEDIUM);
        t.setAllCaps(false);
        t.setPadding(HoloTheme.dp(c, 20), HoloTheme.dp(c, 20), HoloTheme.dp(c, 20), HoloTheme.dp(c, 6));
        return t;
    }

    static void rememberResult(Context context, Game game, String message) {
        context.getSharedPreferences("data-results", Context.MODE_PRIVATE).edit().putString(game.packageName, message).apply();
    }

    private void background(Runnable r) { new Thread(r, "rb-data").start(); }

    /** Runs `work` off the UI thread with `label` as the Data tab's busy line, then toasts its answer (null = `ok`). */
    private void busyWith(String label, final String ok, final java.util.concurrent.Callable<String> work) {
        busy = label;
        if (current == DATA_TAB) select(DATA_TAB);
        background(new Runnable() {
            @Override public void run() {
                String why;
                try {
                    why = work.call();
                } catch (Exception e) {
                    why = e.getMessage() != null ? e.getMessage() : "Something went wrong (" + e.getClass().getSimpleName() + ")";
                }
                final String msg = why == null ? ok : label.replace("…", "") + " failed. " + why;
                rememberResult(c, game, msg);
                new android.os.Handler(android.os.Looper.getMainLooper()).post(new Runnable() {
                    @Override public void run() {
                        busy = null;
                        if (dialog.isShowing() && current == DATA_TAB) select(DATA_TAB);
                        Toast.makeText(c, msg, Toast.LENGTH_LONG).show();
                    }
                });
            }
        });
    }

    /** Progress into the busy line, from the copying thread. */
    private ObbStore.Progress progress(final String verb) {
        return new ObbStore.Progress() {
            @Override public void at(final long done, final long total) {
                content.post(new Runnable() {
                    @Override public void run() {
                        if (busy == null) return;
                        busy = verb + " " + (total > 0 ? (done * 100 / total) + " %" : mb(done)) + "…";
                        if (busyView != null) busyView.setText(busy);
                    }
                });
            }
        };
    }

    private void installObb() {
        final ObbStore.Progress p = progress("Installing the OBB");
        busyWith("Installing the OBB…", "OBB installed for " + game.label, new java.util.concurrent.Callable<String>() {
            @Override public String call() { return ObbStore.install(c, game, p); }
        });
    }

    private void addObb() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        library.pickFile(i, new Consumer<Uri>() {
            @Override public void accept(final Uri uri) {
                final String name = library.nameOf(uri);
                final ObbStore.Progress p = progress("Importing game data");
                busyWith("Importing game data…", "Game data imported for " + game.label, new java.util.concurrent.Callable<String>() {
                    @Override public String call() {
                        String why = ObbStore.add(c, game, uri, name, p);
                        if (why == null && copyInstalled()) why = ObbStore.install(c, game, progress("Installing the OBB"));
                        return why;
                    }
                });
            }
        });
    }

    private void exportSaves() {
        String day = new java.text.SimpleDateFormat("yyyy-MM-dd", java.util.Locale.ROOT).format(new java.util.Date());
        Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip")
                .putExtra(Intent.EXTRA_TITLE, game.label.replaceAll("[\\\\/:*?\"<>|]", "_") + " - save " + day + ".zip");
        library.pickFile(i, new Consumer<Uri>() {
            @Override public void accept(final Uri uri) {
                busyWith("Exporting saves…", "Saves exported", new java.util.concurrent.Callable<String>() {
                    @Override public String call() { return SaveClient.export(c, game, uri); }
                });
            }
        });
    }

    private void importSaves() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip")
                .putExtra(Intent.EXTRA_MIME_TYPES, new String[] {"application/zip", "application/octet-stream",
                        "application/x-zip-compressed"});
        library.pickFile(i, new Consumer<Uri>() {
            @Override public void accept(final Uri uri) {
                busyWith("Importing saves…", "Local files restored. Check your progress in the game. Undo import is available here.",
                        new java.util.concurrent.Callable<String>() {
                            @Override public String call() { return SaveClient.importFrom(c, game, uri); }
                        });
            }
        });
    }

    private void undoImport() {
        confirm("Undo the import?", game.label + " closes if it is open and goes back to the progress it had before the "
                + "last import.", "Undo", new Runnable() {
            @Override public void run() {
                busyWith("Putting the old saves back…", "Old saves restored", new java.util.concurrent.Callable<String>() {
                    @Override public String call() { return SaveClient.undo(c, game); }
                });
            }
        });
    }

    // ------------------------------------------------------------------ Delete

    private View deleteTab() {
        LinearLayout list = list();
        final boolean copy = copyInstalled();
        list.addView(row("Remove the playable copy", copy ? "Uninstalls RetroBug's copy of " + game.label
                + ". Its saves go with it. The original game stays." : "There is no playable copy yet", copy,
                new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        confirm("Remove the playable copy?", "RetroBug's copy of " + game.label + " and its saves are "
                                + "removed. The original game is not touched.", "Remove", new Runnable() {
                            @Override public void run() {
                                dialog.dismiss();
                                c.startActivity(new Intent(Intent.ACTION_DELETE, Uri.parse("package:" + game.copyPackage()))
                                        .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                            }
                        });
                    }
                }));
        if (game.added) {
            final File file = addedFile();
            list.addView(row("Remove from RetroBug", "Deletes the APK you added"
                    + (game.installed ? ". The installed game stays in the library." : " and its settings."), file != null,
                    new View.OnClickListener() {
                        @Override public void onClick(View v) {
                            confirm("Remove from RetroBug?", "The APK you added for " + game.label + " is deleted from "
                                    + "RetroBug.", "Remove", new Runnable() {
                                @Override public void run() {
                                    if (file != null && !file.delete()) {
                                        Toast.makeText(c, "Couldn't remove the file", Toast.LENGTH_SHORT).show();
                                        return;
                                    }
                                    if (!game.installed) store.remove(game.packageName);
                                    dialog.dismiss();
                                    library.refresh();
                                }
                            });
                        }
                    }));
        }
        return scroll(list);
    }

    /** The added APK in the library folder for this game, as the scan found it (never the installed game's own APK). */
    private File addedFile() {
        return game.addedFile != null ? game.addedFile : game.installed ? null : game.apk;
    }

    private void confirm(String title, String body, String yes, final Runnable then) {
        new AlertDialog.Builder(c, android.R.style.Theme_Material_Dialog_Alert)
                .setTitle(title).setMessage(body)
                .setNegativeButton("Cancel", null)
                .setPositiveButton(yes, new DialogInterface.OnClickListener() {
                    @Override public void onClick(DialogInterface d, int w) { then.run(); }
                }).show();
    }

    // ------------------------------------------------------------------ rows

    private LinearLayout list() {
        LinearLayout l = new LinearLayout(c);
        l.setOrientation(LinearLayout.VERTICAL);
        return l;
    }

    private View scroll(View v) {
        ScrollView s = new ScrollView(c);
        int pad = HoloTheme.dp(c, 12);
        s.setPadding(pad, 0, pad, pad);
        s.setClipToPadding(false);
        s.addView(v);
        return s;
    }

    private LinearLayout rowBase(String title, String sub, boolean enabled) {
        LinearLayout r = new LinearLayout(c);
        r.setOrientation(LinearLayout.HORIZONTAL);
        r.setGravity(Gravity.CENTER_VERTICAL);
        int p = HoloTheme.dp(c, 20);
        r.setPadding(p, HoloTheme.dp(c, 14), p, HoloTheme.dp(c, 14));
        r.setBackground(HoloTheme.rect(HoloTheme.PANEL, 16, c));
        r.setMinimumHeight(HoloTheme.dp(c, 54));
        LinearLayout texts = new LinearLayout(c);
        texts.setOrientation(LinearLayout.VERTICAL);
        texts.addView(HoloTheme.text(c, title, 17, enabled ? HoloTheme.TEXT : HoloTheme.TEXT_3, HoloTheme.REGULAR));
        if (sub != null) texts.addView(HoloTheme.text(c, sub, 13, enabled ? HoloTheme.TEXT_2 : HoloTheme.TEXT_3, HoloTheme.REGULAR));
        r.addView(texts, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        return r;
    }

    private View divided(View row) {
        LinearLayout w = list();
        w.addView(row);
        w.setPadding(0, 0, 0, HoloTheme.dp(c, 6));
        return w;
    }

    private View row(String title, String sub, boolean enabled, View.OnClickListener click) {
        LinearLayout r = rowBase(title, sub, enabled);
        if (enabled && click != null) {
            r.setBackground(HoloTheme.card(c));
            r.setOnClickListener(click);
        }
        return divided(r);
    }

    private View valueRow(String title, String value, String sub, TextView[] valueOut, View.OnClickListener click) {
        LinearLayout r = rowBase(title, sub, true);
        TextView v = HoloTheme.text(c, value, 15, HoloTheme.accent(c), HoloTheme.MEDIUM);
        v.setPadding(HoloTheme.dp(c, 16), 0, 0, 0);
        valueOut[0] = v;
        r.addView(v);
        r.setBackground(HoloTheme.card(c));
        r.setOnClickListener(click);
        return divided(r);
    }

    private View switchRow(String title, String sub, boolean on, CompoundButton.OnCheckedChangeListener l) {
        LinearLayout r = rowBase(title, sub, true);
        final Switch s = SettingsScreen.toggle(c, "", on);
        s.setPadding(0, 0, 0, 0);
        s.setMinimumHeight(0);
        s.setBackground(null);
        s.setContentDescription(title);
        s.setOnCheckedChangeListener(l);
        r.addView(s);
        r.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { s.toggle(); }
        });
        r.setBackground(HoloTheme.card(c));
        return divided(r);
    }
}
