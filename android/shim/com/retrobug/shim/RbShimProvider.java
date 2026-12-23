// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// Entry point of the targetSdk compatibility shims in a repackaged game. The repackager adds this provider to
// the game's manifest (not exported, highest initOrder) because the platform creates providers on the main
// thread after the Application object is attached but before Application.onCreate, any activity or any
// service — early enough for every shim, with no change to the game's own classes. It reads
// assets/rb32/rbshim.properties (written by com.retrobug.launcher.ShimPlan) and runs the listed shims. It
// serves no data.
package com.retrobug.shim;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.util.Log;

import java.io.InputStream;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Properties;

public final class RbShimProvider extends ContentProvider {
    static final String CONFIG = "rb32/rbshim.properties";

    @Override public boolean onCreate() {
        Properties p = new Properties();
        try (InputStream in = getContext().getAssets().open(CONFIG)) {
            p.load(in);
            int target = Integer.parseInt(p.getProperty("targetSdk", "").trim());
            List<String> ids = new ArrayList<>();
            for (String s : Arrays.asList(p.getProperty("shims", "").split(","))) if (!s.trim().isEmpty()) ids.add(s.trim());
            Log.i(Shims.TAG, "shims: " + ids + " for original targetSdk " + target + " (" + getContext().getPackageName() + ")");
            Shims.apply(getContext(), target, ids);
            String game = originalPackage(getContext().getPackageName());
            if ("com.tapulous.taptaprevenge4".equals(game) || "1".equals(p.getProperty("prepareExternalStorage"))) {
                // These games construct paths under Android/data before calling Context.
                // Ask Android to provision the package root before the first resource extraction.
                if (getContext().getExternalFilesDir(null) == null) {
                    Log.w(Shims.TAG, "External game storage unavailable for " + game);
                }
            }
        } catch (Throwable t) {
            Log.i(Shims.TAG, "shims FAILED: could not read assets/" + CONFIG + ": " + t);
        }
        String settings = fetchSettings();
        if ("1".equals(setting(settings, "overlay"))) Overlay.install(getContext());
        String scale = setting(settings, "scale");  // M6 render scale (75 / 50); absent = 100, untouched
        if ("75".equals(scale) || "50".equals(scale)) RenderScale.install(getContext(), Integer.parseInt(scale));
        if (!"game".equals(setting(settings, "pad"))) Controller.install(getContext());
        keepAdCrashHandler();
        answerCpuInfoForOldUnity();
        return true;
    }

    private boolean hasClass(String name) {
        try {
            Class.forName(name, false, getContext().getClassLoader());
            return true;
        } catch (Throwable absent) {
            return false;
        }
    }

    /** Removes the race itself where it can be reached: each Heyzap client's map of running requests. */
    @SuppressWarnings("unchecked")
    private void guardHeyzapRequests() {
        for (String owner : new String[] {"com.heyzap.internal.APIClient", "com.heyzap.internal.FileFetchClient"}) {
            try {
                java.lang.reflect.Field held = Class.forName(owner, true, getContext().getClassLoader()).getDeclaredField("client");
                held.setAccessible(true);
                Object client = held.get(null);
                if (client == null) continue;
                java.lang.reflect.Field requests = Class.forName("com.heyzap.http.AsyncHttpClient", false, getContext().getClassLoader())
                        .getDeclaredField("requestMap");
                requests.setAccessible(true);
                java.util.Map<Object, Object> now = (java.util.Map<Object, Object>) requests.get(client);
                java.util.Map<Object, Object> safe = RaceSafe.guard(now);
                if (safe != now) {
                    requests.set(client, safe);
                    java.lang.reflect.Field threads = requests.getDeclaringClass().getDeclaredField("threadPool");
                    threads.setAccessible(true);
                    threads.set(client, RaceSafe.cappedPool());
                    android.util.Log.i("RBSHIM", "ad library's request list made thread-safe, threads capped (" + owner + ")");
                }
            } catch (Throwable otherShape) {
                // A different version of the library: the crash handler still covers it.
            }
        }
    }

    private java.util.concurrent.ExecutorService heyzapPool;

    private void capHeyzapThreads() {
        try {
            Class<?> pools = Class.forName("com.heyzap.internal.ExecutorPool", true, getContext().getClassLoader());
            Object now = pools.getDeclaredMethod("getInstance").invoke(null);
            if (heyzapPool != null && now == heyzapPool) return;
            java.lang.reflect.Field ref = pools.getDeclaredField("ref");
            java.lang.reflect.Field pool = pools.getDeclaredField("pool");
            ref.setAccessible(true);
            pool.setAccessible(true);
            java.util.concurrent.ExecutorService capped = RaceSafe.cappedPool();
            pool.set(ref.get(null), capped);
            heyzapPool = capped;
            android.util.Log.i("RBSHIM", "ad library's thread pool capped");
        } catch (Throwable otherShape) {
            // A different version of the library: left as it is.
        }
    }

    private void keepAdCrashHandler() {
        AdCrash.install();
        // The library that needs this also gets a handler set over ours long after the last screen change.
        if (hasClass("com.heyzap.http.AsyncHttpClient")) {
            final android.os.Handler main = new android.os.Handler(android.os.Looper.getMainLooper());
            main.postDelayed(new Runnable() {
                @Override public void run() {
                    AdCrash.install();
                    guardHeyzapRequests();
                    capHeyzapThreads();
                    main.postDelayed(this, 1000);
                }
            }, 1000);
        }
        android.content.Context app = getContext().getApplicationContext();
        if (!(app instanceof android.app.Application)) return;
        ((android.app.Application) app).registerActivityLifecycleCallbacks(new Shims.Lifecycle() {
            @Override public void onActivityResumed(android.app.Activity a) { AdCrash.install(); }
        });
    }

    /**
     * Unity 3 and 4 players read /proc/cpuinfo in Java before loading their engine and, finding no ARMv7/VFP words in
     * a 64-bit kernel's answer, skip System.loadLibrary("unity") or show "your hardware does not support this
     * application". Those players ship libmono + libunity and no libmain (which later players load instead); for them
     * only, Java's open of /proc/cpuinfo is answered with an ARMv7 one, and the player runs its own load order.
     */
    private void answerCpuInfoForOldUnity() {
        try {
            ClassLoader loader = getContext().getClassLoader();
            if (!(loader instanceof dalvik.system.BaseDexClassLoader)) return;
            dalvik.system.BaseDexClassLoader dex = (dalvik.system.BaseDexClassLoader) loader;
            if (dex.findLibrary("main") != null || dex.findLibrary("mono") == null || dex.findLibrary("unity") == null) return;
            final String fake = new java.io.File(getContext().getFilesDir(), "rb-cpuinfo").getAbsolutePath();
            try (java.io.OutputStream o = new java.io.FileOutputStream(fake)) {
                o.write(("Processor\t: ARMv7 Processor rev 0 (v7l)\nprocessor\t: 0\n"
                        + "Features\t: swp half thumb fastmult vfp edsp neon vfpv3 tls vfpv4 idiva idivt\n"
                        + "CPU implementer\t: 0x41\nCPU architecture: 7\n").getBytes("UTF-8"));
            }
            Class<?> libcore = Class.forName("libcore.io.Libcore");
            Class<?> os = Class.forName("libcore.io.Os");
            java.lang.reflect.Field field = libcore.getDeclaredField("os");
            field.setAccessible(true);
            final Object real = field.get(null);
            field.set(null, java.lang.reflect.Proxy.newProxyInstance(os.getClassLoader(), new Class<?>[] {os},
                    new java.lang.reflect.InvocationHandler() {
                        @Override public Object invoke(Object p, java.lang.reflect.Method m, Object[] args) throws Throwable {
                            if (args != null && args.length == 3 && "open".equals(m.getName()) && "/proc/cpuinfo".equals(args[0])) {
                                args[0] = fake;
                            }
                            try {
                                return m.invoke(real, args);
                            } catch (java.lang.reflect.InvocationTargetException e) {
                                throw e.getCause();
                            }
                        }
                    }));
            Log.i(Shims.TAG, "old Unity player: /proc/cpuinfo answered as ARMv7 for its CPU check");
        } catch (Throwable t) {
            Log.i(Shims.TAG, "old Unity player: cpuinfo not replaced: " + t);
        }
    }

    /** The value of `key` in "key=value" settings text (GameSettings.format), null when absent. Exact key match. */
    static String setting(String text, String key) {
        for (String line : text.split("\n")) {
            int eq = line.indexOf('=');
            if (eq == key.length() && line.startsWith(key)) return line.substring(eq + 1).trim();
        }
        return null;
    }

    static final String SETTINGS_AUTHORITY = "com.retrobug.launcher.settings";
    static final String SETTINGS_FILE = "rb-settings.properties";

    /**
     * The player's settings for this game, from the RetroBug launcher (its SettingsProvider answers only this copy),
     * saved to getFilesDir()/rb-settings.properties for the native runtime, which reads it at boot. When the launcher
     * cannot be asked (uninstalled, or it refuses), the last saved settings stand; none saved means the defaults.
     */
    private String fetchSettings() {
        java.io.File file = new java.io.File(getContext().getFilesDir(), SETTINGS_FILE);
        String pkg = getContext().getPackageName();
        String original = originalPackage(pkg);
        String text = null;
        try (Cursor c = getContext().getContentResolver().query(
                Uri.parse("content://" + SETTINGS_AUTHORITY + "/" + original), null, null, null, null)) {
            if (c != null && c.moveToFirst()) text = c.getString(0);
        } catch (Throwable t) {
            Log.i(Shims.TAG, "settings: the launcher could not be asked (" + t + "); using the last saved ones");
        }
        if (text != null) {
            try (java.io.OutputStream o = new java.io.FileOutputStream(file)) {
                o.write(text.getBytes("UTF-8"));
            } catch (Throwable t) {
                Log.i(Shims.TAG, "settings: could not save " + file + ": " + t);
            }
            Log.i(Shims.TAG, "settings: " + text.replace('\n', ' ').trim());
            return text;
        }
        try (java.io.InputStream in = new java.io.FileInputStream(file)) {
            java.io.ByteArrayOutputStream all = new java.io.ByteArrayOutputStream();
            byte[] b = new byte[4096];
            for (int n; (n = in.read(b)) > 0 && all.size() < (64 << 10); ) all.write(b, 0, n);
            return all.toString("UTF-8");
        } catch (Throwable t) {
            return "";
        }
    }

    static String originalPackage(String pkg) {
        if (pkg.endsWith(".compat.rb")) return pkg.substring(0, pkg.length() - ".compat.rb".length());
        return pkg.endsWith(".rb") ? pkg.substring(0, pkg.length() - ".rb".length()) : pkg;
    }

    @Override public Cursor query(Uri u, String[] proj, String sel, String[] args, String order) { return null; }
    @Override public String getType(Uri u) { return null; }
    @Override public Uri insert(Uri u, ContentValues v) { return null; }
    @Override public int delete(Uri u, String sel, String[] args) { return 0; }
    @Override public int update(Uri u, ContentValues v, String sel, String[] args) { return 0; }
}
