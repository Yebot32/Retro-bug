// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// The home screen: every 32-bit game on this device and every APK the player added, as an app-drawer grid. A tap
// opens the converted copy, rebuilding it first when it uses an older runtime.
// A long press opens the game's menu. Installs and uninstalls anywhere on the device refresh the grid.
package com.retrobug.launcher;

import android.content.BroadcastReceiver;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.os.Build;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.BaseAdapter;
import android.widget.EditText;
import android.widget.GridView;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.Executor;
import java.util.function.Consumer;

final class LibraryScreen extends LinearLayout {
    interface Host {
        void addApk();
        void openSettings();
        void speaking(boolean active);
        /** A document picker; `done` gets the chosen file (not called when the player backs out). */
        void pickFile(Intent intent, Consumer<android.net.Uri> done);
        /** A picked file's display name, or null. */
        String nameOf(android.net.Uri uri);
    }

    void pickFile(Intent intent, Consumer<android.net.Uri> done) { host.pickFile(intent, done); }

    String nameOf(android.net.Uri uri) { return host.nameOf(uri); }

    private static final int RECEIVER_NOT_EXPORTED = 0x4;  // Context.RECEIVER_NOT_EXPORTED (API 33)

    private final Host host;
    private final GameCatalog catalog;
    private final ArtCache art;
    private final GameSettingsStore settings;
    private final List<Game> games = new ArrayList<>();
    /** The keys of the games being converted: a rescan's fresh Game objects learn it from here, not from the old ones. */
    private final java.util.Set<String> converting = new java.util.HashSet<>();
    private final Adapter adapter = new Adapter();
    private final TextView empty;
    private final GridView grid;
    private boolean scanning = false, rescan = false;
    private final List<Game> visible = new ArrayList<>();
    final BugBanner banner;
    private final EditText search;
    private final TextView count, add, more, clear, hint;
    private final LinearLayout field;
    private String query = "";
    private long playRequest = 0;
    private Game pendingPlay;

    private final BroadcastReceiver packages = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent i) { refresh(); }
    };

    LibraryScreen(Context c, Executor bg, Host host) {
        super(c);
        this.host = host;
        this.catalog = new GameCatalog(c, bg);
        this.art = new ArtCache(c, bg);
        this.settings = new GameSettingsStore(c);
        setOrientation(VERTICAL);
        setBackground(HoloTheme.background());
        int gap = HoloTheme.dp(c, 12);
        setPadding(gap, gap, gap, 0);
        setFocusableInTouchMode(true);
        hint = HoloTheme.text(c, "Hold a game to manage saves and settings", 13, HoloTheme.TEXT_3, HoloTheme.REGULAR);
        banner = new BugBanner(c, hint, host);
        LinearLayout tools = new LinearLayout(c);
        tools.setOrientation(VERTICAL);
        LinearLayout top = new LinearLayout(c) {
            @Override protected void onMeasure(int width, int height) {
                int w = MeasureSpec.getSize(width);
                int h = MeasureSpec.getSize(height);
                float density = getResources().getDisplayMetrics().density;
                boolean side = BannerLayout.sideBySide(w, h, density);
                setOrientation(side ? HORIZONTAL : VERTICAL);
                LayoutParams lp = (LayoutParams) banner.getLayoutParams();
                lp.width = BannerLayout.width(w, side, density);
                lp.height = BannerLayout.height(lp.width);
                lp.gravity = Gravity.CENTER;
                lp.rightMargin = side ? gap * 2 : 0;
                lp.bottomMargin = side ? 0 : gap;
                super.onMeasure(width, height);
            }
        };
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.addView(banner, new LayoutParams(0, 0));
        top.addView(tools, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        addView(top, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        LinearLayout actions = new LinearLayout(c);
        actions.setGravity(Gravity.CENTER_VERTICAL);
        count = HoloTheme.text(c, "Library", 19, HoloTheme.TEXT, HoloTheme.MEDIUM);
        actions.addView(count, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        more = HoloTheme.barAction(c, "Settings");
        more.setOnClickListener(new OnClickListener() { public void onClick(View v) { host.openSettings(); } });
        actions.addView(more);
        add = HoloTheme.buttonView(c, "+ Add", true);
        add.setContentDescription("Add games");
        add.setOnClickListener(new OnClickListener() { public void onClick(View v) { host.addApk(); } });
        actions.addView(add);
        tools.addView(actions);
        field = new LinearLayout(c);
        field.setGravity(Gravity.CENTER_VERTICAL);
        field.setBackground(HoloTheme.rect(HoloTheme.PANEL_RAISED, 14, c));
        search = new EditText(c);
        search.setBackground(null);
        search.setSingleLine();
        search.setTextSize(16);
        search.setTextColor(HoloTheme.TEXT);
        search.setHintTextColor(HoloTheme.TEXT_2);
        search.setHint("Search games");
        search.setPadding(gap, 0, gap, 0);
        search.setMinimumHeight(HoloTheme.dp(c, 48));
        search.setImeOptions(android.view.inputmethod.EditorInfo.IME_ACTION_DONE);
        field.addView(search, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        clear = HoloTheme.barAction(c, "Clear");
        clear.setTextColor(HoloTheme.TEXT);
        clear.setVisibility(GONE);
        clear.setOnClickListener(new OnClickListener() { public void onClick(View v) { search.setText(""); } });
        field.addView(clear);
        LayoutParams fieldParams = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        fieldParams.topMargin = gap;
        tools.addView(field, fieldParams);
        hint.setPadding(gap / 2, gap, 0, gap);
        addView(hint);
        empty = HoloTheme.text(c, "Looking for your games…", 16, HoloTheme.TEXT_2, HoloTheme.LIGHT);
        empty.setGravity(Gravity.CENTER);
        int p = HoloTheme.dp(c, 32);
        empty.setPadding(p, p, p, p);
        addView(empty, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        grid = new GridView(c);
        grid.setColumnWidth(HoloTheme.dp(c, 128));
        grid.setNumColumns(GridView.AUTO_FIT);
        grid.setStretchMode(GridView.STRETCH_COLUMN_WIDTH);
        grid.setVerticalSpacing(gap);
        grid.setHorizontalSpacing(gap);
        int gp = HoloTheme.dp(c, 8);
        grid.setPadding(0, 0, 0, gp);
        grid.setClipToPadding(false);
        grid.setSelector(new android.graphics.drawable.ColorDrawable(0));
        grid.setAdapter(adapter);
        search.addTextChangedListener(new android.text.TextWatcher() {
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            public void onTextChanged(CharSequence s, int start, int before, int count) {}
            public void afterTextChanged(android.text.Editable s) {
                query = searchKey(s.toString());
                clear.setVisibility(s.length() == 0 ? GONE : VISIBLE);
                filter();
                grid.setSelection(0);
            }
        });
        grid.setOnItemClickListener(new android.widget.AdapterView.OnItemClickListener() {
            @Override public void onItemClick(android.widget.AdapterView<?> a, View v, int pos, long id) { tap(visible.get(pos)); }
        });
        grid.setOnItemLongClickListener(new android.widget.AdapterView.OnItemLongClickListener() {
            @Override public boolean onItemLongClick(android.widget.AdapterView<?> a, View v, int pos, long id) {
                GameMenu.show(getContext(), visible.get(pos), art, settings, LibraryScreen.this);
                return true;
            }
        });
        addView(grid, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));
    }

    private static String searchKey(String s) {
        return s.trim().replace(" ", "").toLowerCase(java.util.Locale.ROOT);
    }

    private boolean matches(Game g) {
        return query.isEmpty() || searchKey(g.label).contains(query);
    }

    private void filter() {
        visible.clear();
        for (Game g : games) if (matches(g)) visible.add(g);
        updateResults();
    }

    private void updateResults() {
        adapter.notifyDataSetChanged();
        count.setText(visible.size() + (visible.size() == 1 ? " game" : " games"));
        empty.setText(scanning ? "Looking for your games…" : !query.isEmpty() ? "No matches. Try another title."
                : "Your library is empty. Tap + Add to choose a game or folder.");
        empty.setVisibility(visible.isEmpty() ? VISIBLE : GONE);
    }

    void restyle() {
        Context c = getContext();
        setBackground(HoloTheme.background());
        count.setTextColor(HoloTheme.TEXT);
        empty.setTextColor(HoloTheme.TEXT_2);
        field.setBackground(HoloTheme.rect(HoloTheme.PANEL_RAISED, 14, c));
        search.setTextColor(HoloTheme.TEXT);
        search.setHintTextColor(HoloTheme.TEXT_2);
        clear.setTextColor(HoloTheme.TEXT);
        clear.setBackground(HoloTheme.tile(c));
        more.setBackground(HoloTheme.tile(c));
        hint.setTextColor(HoloTheme.TEXT_3);
        banner.restyle();
        adapter.notifyDataSetChanged();
    }

    @Override protected void onAttachedToWindow() {
        add.setTextColor(HoloTheme.onAccent());
        add.setBackground(HoloTheme.button(getContext(), true));
        more.setTextColor(HoloTheme.accent(getContext()));
        super.onAttachedToWindow();
        // The detached grid misses adapter notifications while Settings is open.
        grid.invalidateViews();
        IntentFilter f = new IntentFilter();
        f.addAction(Intent.ACTION_PACKAGE_ADDED);
        f.addAction(Intent.ACTION_PACKAGE_REMOVED);
        f.addAction(Intent.ACTION_PACKAGE_REPLACED);
        f.addDataScheme("package");
        if (Build.VERSION.SDK_INT >= 33) getContext().registerReceiver(packages, f, RECEIVER_NOT_EXPORTED);
        else getContext().registerReceiver(packages, f);
        refresh();
    }

    @Override protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        try {
            getContext().unregisterReceiver(packages);
        } catch (IllegalArgumentException ignored) {
            // never registered
        }
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) openPendingGame();
    }

    /** Rescans the device; a request during a scan runs once more after it. */
    void refresh() {
        if (scanning) {
            rescan = true;
            return;
        }
        scanning = true;
        final boolean first = games.isEmpty();
        catalog.refresh(new GameCatalog.Listener() {
            @Override public void onGame(Game g) {
                if (first) {  // the first scan fills the grid as games are found; later ones swap in at the end
                    games.add(g);
                    if (matches(g)) visible.add(g);
                    updateResults();
                }
            }

            @Override public void onDone(List<Game> all) {
                LibraryRules.keepConverting(all, converting);  // a conversion in flight outlives the rescans it triggers
                games.clear();
                games.addAll(all);
                scanning = false;
                filter();
                if (rescan) {
                    rescan = false;
                    refresh();
                }
            }
        });
    }

    private Game find(String key) {
        for (Game g : games) if (g.key.equals(key)) return g;
        return null;
    }

    /** The live entry for a key, or null when the library no longer lists it. */
    Game current(String key) {
        for (Game g : games) if (g.key.equals(key)) return g;
        return null;
    }

    void tap(final Game g) {
        Context c = getContext();
        switch (g.state) {
            case READY: {
                long request = beginPlayRequest();
                if (!needsRuntimeUpdate(g) || !convert(g, request)) openGame(g);
                return;
            }
            case UNREADABLE:
                Toast.makeText(c, g.reason(), Toast.LENGTH_LONG).show();
                return;
            case CONVERTING:
                // Backed out of Android's install prompt? This brings it back; the conversion is waiting on it.
                if (!RepackInstaller.reconfirm(c)) {
                    Toast.makeText(c, "Already getting " + g.label + " ready", Toast.LENGTH_SHORT).show();
                }
                return;
            default:
                convert(g, beginPlayRequest());
        }
    }

    private long beginPlayRequest() {
        pendingPlay = null;
        return ++playRequest;
    }

    private boolean needsRuntimeUpdate(Game game) {
        if (!game.hasConversionSource()) return false;
        try {
            ApplicationInfo copy = getContext().getPackageManager()
                    .getApplicationInfo(game.copyPackage(), PackageManager.GET_META_DATA);
            int stamp = copy.metaData == null ? 0 : copy.metaData.getInt(ApkRepackager.RUNTIME_META, 0);
            return LibraryRules.needsRuntimeUpdate(stamp);
        } catch (PackageManager.NameNotFoundException ignored) {
            return false;
        }
    }

    private void openPendingGame() {
        if (pendingPlay == null || !isShown() || !hasWindowFocus()) return;
        Game game = pendingPlay;
        pendingPlay = null;
        openGame(game);
    }

    private void openGame(Game game) {
        Context context = getContext();
        Intent launch = context.getPackageManager().getLaunchIntentForPackage(game.copyPackage());
        if (launch != null) {
            try {
                context.startActivity(launch);
                return;
            } catch (ActivityNotFoundException | SecurityException ignored) {
                // The package may have changed since Android resolved its activity.
            }
        }
        String message = "Couldn't open " + game.label + ".";
        if (!game.copyOnly) message += " Try making it playable again.";
        Toast.makeText(context, message, Toast.LENGTH_LONG).show();
        refresh();
    }

    void convert(Game game) { convert(game, 0); }

    private boolean convert(final Game g, final long request) {
        final Context c = getContext();
        if (g.copyOnly) {
            Toast.makeText(c, "Add the original APK to rebuild this game.", Toast.LENGTH_LONG).show();
            return false;
        }
        final Game.State before = g.state;
        final String key = g.key;
        boolean started = ConvertJob.start(c, g, settings.get(g.packageName), new ConvertJob.Callback() {
            @Override public void onProgress(String line) {}

            @Override public void onDone(boolean ok, String report) {
                converting.remove(key);
                Game now = find(key);  // a rescan during the conversion replaced the Game object the tap started with
                if (now != null) now.state = ok ? Game.State.READY : before;
                adapter.notifyDataSetChanged();
                if (!ok) {
                    String message = "Couldn't install a copy of " + g.label + ".";
                    if (report != null && report.contains("INSTALL_FAILED_VERIFICATION_FAILURE")) {
                        message = "Android's app verifier blocked this copy of " + g.label + ".";
                    } else if (report != null && report.contains("INSTALL_FAILED_UPDATE_INCOMPATIBLE")) {
                        message = "Android could not replace the installed copy of " + g.label + " because its signature differs.";
                    }
                    Toast.makeText(c, message + " Long press the game and open Details.", Toast.LENGTH_LONG).show();
                }
                String warning = "";
                if (report != null) for (String line : report.split("\n")) {
                    if (line.startsWith("Backup skipped: ")) warning += line + "\n";
                    if (line.startsWith("obb: ") && !line.equals("obb: installed for the copy"))
                        warning += "OBB installation failed. " + line.substring(5) + "\n";
                }
                if (!warning.isEmpty()) {
                    GameMenu.rememberResult(c, g, warning.trim());
                    Toast.makeText(c, g.label + " · " + warning + "See Data for details.", Toast.LENGTH_LONG).show();
                }
                refresh();
                if (request != 0 && request == playRequest && (ok || before == Game.State.READY)) {
                    pendingPlay = g;
                    openPendingGame();
                }
            }
        });
        if (!started) {
            if (request == 0 || before != Game.State.READY) {
                Toast.makeText(c, "Another game is getting ready. Try again in a moment.", Toast.LENGTH_SHORT).show();
            }
            return false;
        }
        converting.add(key);
        g.state = Game.State.CONVERTING;
        adapter.notifyDataSetChanged();
        return true;
    }

    private final class Adapter extends BaseAdapter {
        @Override public int getCount() { return visible.size(); }
        @Override public Object getItem(int i) { return visible.get(i); }
        @Override public long getItemId(int i) { return i; }

        @Override public View getView(int pos, View convert, ViewGroup parent) {
            final GameTile t = convert instanceof GameTile ? (GameTile) convert : new GameTile(getContext());
            final Game g = visible.get(pos);
            boolean fresh = t.game != g;
            t.bind(g);
            if (fresh) {
                t.setIcon(null);
                art.icon(g, new Consumer<Bitmap>() {
                    @Override public void accept(Bitmap b) {
                        if (t.game == g) t.setIcon(b);
                    }
                });
            }
            return t;
        }
    }
}
