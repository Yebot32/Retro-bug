// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// The targetSdk compatibility shims, executed inside a repackaged game's own process (RbShimProvider) and by
// the launcher's on-device check (`-e shimcheck 1`). Which shims run, and the target to restore, is decided
// at repackage time by com.retrobug.launcher.ShimPlan — see that file for why each exists. This side only
// carries them out and says what it did: every shim logs one line on tag RBSHIM, "shim <id>: ..." when it is
// applied and "shim <id> FAILED: ..." when the platform refused it, so a game that still breaks names the
// shim that did not hold.
//
// Compiled into two places: the launcher's classes.dex, and on its own (d8 --min-api 24) into
// assets/rbshim.dex, which the repackager adds to a game as an extra classesN.dex. Public API only, API <= 24.
package com.retrobug.shim;

import android.os.Parcel;
import android.os.IBinder;
import android.app.Activity;
import android.app.Application;
import android.content.ComponentCallbacks;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.PermissionInfo;
import android.content.res.Configuration;
import android.os.Bundle;
import android.os.StrictMode;
import android.util.Log;

import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.Map;
import java.util.ArrayList;
import java.util.List;

public final class Shims {
    public static final String TAG = "RBSHIM";
    public static final String TARGET_SDK = "target-sdk";
    public static final String RECEIVERS = "receivers";
    public static final String DEVICE_IDS = "device-ids";
    public static final String STRICT_NETWORK = "strict-network";
    public static final String FILE_URI = "file-uri";
    public static final String PERMISSIONS = "permissions";
    static final int PERMISSION_REQUEST = 0x5242;

    private Shims() {}

    private static void say(List<String> out, String line) {
        Log.i(TAG, line);
        if (out != null) out.add(line);
    }

    /**
     * Runs the listed shims (unknown ids are named and skipped). Must be called on the main thread: the
     * StrictMode thread policy it relaxes is the main thread's own.
     */
    public static List<String> apply(Context ctx, int targetSdk, List<String> ids) {
        List<String> out = new ArrayList<>();
        for (String id : ids) {
            try {
                switch (id) {
                    case TARGET_SDK: targetSdk(ctx, targetSdk, out); break;
                    case STRICT_NETWORK: strictNetwork(out); break;
                    case FILE_URI: fileUri(out); break;
                    case PERMISSIONS: permissions(ctx, out); break;
                    case RECEIVERS: receivers(out); break;
                    case DEVICE_IDS: deviceIds(out); break;
                    default: say(out, "shim " + id + " FAILED: unknown shim id (newer repackager than runtime?)");
                }
            } catch (Throwable t) {
                say(out, "shim " + id + " FAILED: " + t);
            }
        }
        return out;
    }

    // ---------------------------------------------------------------- target-sdk

    /**
     * Sets the process's ApplicationInfo.targetSdkVersion. Context.getApplicationInfo() of the application,
     * its activities and services is one shared object (LoadedApk's), which is what the in-process checks read.
     * LoadedApk swaps in a fresh copy when the system pushes an application-info update (overlay or theme
     * changes), so the value is re-asserted on every configuration change and activity creation.
     */
    static void targetSdk(Context ctx, final int target, List<String> out) {
        final Context app = ctx.getApplicationContext() != null ? ctx.getApplicationContext() : ctx;
        ApplicationInfo ai = app.getApplicationInfo();
        int was = ai.targetSdkVersion;
        ai.targetSdkVersion = target;
        say(out, "shim " + TARGET_SDK + ": in-process targetSdk " + was + " -> " + target
                + " (implicit service intents, MODE_WORLD_*, legacy compat paths)");
        if (app instanceof Application) {
            final Runnable reassert = new Runnable() {
                @Override public void run() {
                    ApplicationInfo now = app.getApplicationInfo();
                    if (now.targetSdkVersion != target) {
                        Log.i(TAG, "shim " + TARGET_SDK + ": re-applied (" + now.targetSdkVersion + " -> " + target
                                + ", ApplicationInfo was replaced)");
                        now.targetSdkVersion = target;
                    }
                }
            };
            ((Application) app).registerComponentCallbacks(new ComponentCallbacks() {
                @Override public void onConfigurationChanged(Configuration c) { reassert.run(); }
                @Override public void onLowMemory() {}
            });
            ((Application) app).registerActivityLifecycleCallbacks(new Lifecycle() {
                @Override public void onActivityCreated(Activity a, Bundle b) { reassert.run(); }
                @Override public void onActivityResumed(Activity a) { reassert.run(); }
            });
        }
    }

    // ---------------------------------------------------------------- strict-network / file-uri

    static void strictNetwork(List<String> out) {
        permitMainThreadNetwork();
        // handleBindApplication puts the saved policy back once providers are created: apply it again after that.
        new android.os.Handler(android.os.Looper.getMainLooper()).post(new Runnable() {
            @Override public void run() { permitMainThreadNetwork(); }
        });
        say(out, "shim " + STRICT_NETWORK + ": main-thread network allowed (no NetworkOnMainThreadException)");
    }

    private static void permitMainThreadNetwork() {
        StrictMode.setThreadPolicy(new StrictMode.ThreadPolicy.Builder(StrictMode.getThreadPolicy())
                .permitNetwork().build());
    }

    static void fileUri(List<String> out) {
        // VmPolicy.Builder has no public way to drop one detection, and file-URI exposure is the only VM
        // detection the platform turns on for a release app at this target, so LAX loses nothing else.
        StrictMode.setVmPolicy(StrictMode.VmPolicy.LAX);
        say(out, "shim " + FILE_URI + ": file:// Uris may leave the process (no FileUriExposedException)");
    }

    // ---------------------------------------------------------------- receivers

    /**
     * Android 14 checks the export flag in the system server against the copy's real target, so the in-process target
     * does not help: the request itself is given the flag, by standing in front of this process's activity manager.
     */
    static void receivers(List<String> out) throws Exception {
        if (android.os.Build.VERSION.SDK_INT < 34) return;
        Field holder = android.app.ActivityManager.class.getDeclaredField("IActivityManagerSingleton");
        holder.setAccessible(true);
        final Object singleton = holder.get(null);
        Class<?> type = Class.forName("android.util.Singleton");
        type.getMethod("get").invoke(singleton);  // creates the instance before it is replaced
        Field instance = type.getDeclaredField("mInstance");
        instance.setAccessible(true);
        final Object real = instance.get(singleton);
        Class<?> am = Class.forName("android.app.IActivityManager");
        instance.set(singleton, Proxy.newProxyInstance(am.getClassLoader(), new Class<?>[]{am},
                new InvocationHandler() {
                    @Override public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
                        // The flags are the last argument of registerReceiver and of registerReceiverWithFeature.
                        if (m.getName().startsWith("registerReceiver") && args != null
                                && args[args.length - 1] instanceof Integer) {
                            args[args.length - 1] = ReceiverFlags.withExport((Integer) args[args.length - 1]);
                        }
                        try {
                            return m.invoke(real, args);
                        } catch (InvocationTargetException e) {
                            throw e.getCause();
                        }
                    }
                }));
        say(out, "shim " + RECEIVERS + ": registerReceiver without RECEIVER_* is exported, as before Android 14");
    }

    // ---------------------------------------------------------------- device-ids

    /**
     * Stands in front of this process's two telephony binders and turns the identifier refusal into "no ID". The
     * binder cache is filled before TelephonyManager first asks, so the game's Java and native calls both pass here.
     */
    @SuppressWarnings("unchecked")
    static void deviceIds(List<String> out) throws Exception {
        if (android.os.Build.VERSION.SDK_INT < 29) return;
        Class<?> manager = Class.forName("android.os.ServiceManager");
        Method lookup = manager.getMethod("getService", String.class);
        Field field = manager.getDeclaredField("sCache");
        field.setAccessible(true);
        Map<String, IBinder> cache = (Map<String, IBinder>) field.get(null);
        for (String name : new String[]{"phone", "iphonesubinfo"}) {
            IBinder real = (IBinder) lookup.invoke(null, name);
            if (real != null) cache.put(name, refusalAsNone(real));  // a tablet without a radio has neither
        }
        say(out, "shim " + DEVICE_IDS + ": a refused device or subscriber ID reads as none");
    }

    private static IBinder refusalAsNone(final IBinder real) {
        return (IBinder) Proxy.newProxyInstance(IBinder.class.getClassLoader(), new Class<?>[]{IBinder.class},
                new InvocationHandler() {
                    @Override public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
                        // No local interface, so the framework's stub talks to this object's transact.
                        if (m.getName().equals("queryLocalInterface")) return null;
                        if (m.getName().equals("equals")) return proxy == args[0];
                        Object result;
                        try {
                            result = m.invoke(real, args);
                        } catch (InvocationTargetException e) {
                            throw e.getCause();
                        }
                        if (m.getName().equals("transact") && args[2] != null) {
                            blankRefusal((Parcel) args[2]);
                        }
                        return result;
                    }
                });
    }

    private static void blankRefusal(Parcel reply) {
        int at = reply.dataPosition();
        try {
            reply.readException();
            reply.setDataPosition(at);
        } catch (SecurityException e) {
            if (!DeviceIds.isRefusal(e.getMessage())) {
                reply.setDataPosition(at);
                return;
            }
            // The refused calls all return a String: answer "no exception, null".
            reply.setDataSize(0);
            reply.setDataPosition(0);
            reply.writeNoException();
            reply.writeString(null);
            reply.setDataPosition(0);
        } catch (RuntimeException e) {
            reply.setDataPosition(at);
        }
    }

    // ---------------------------------------------------------------- permissions

    /** The dangerous permissions among {@code requested} that this process does not hold. */
    public static List<String> missingDangerous(Context ctx, String[] requested) {
        List<String> missing = new ArrayList<>();
        if (requested == null) return missing;
        PackageManager pm = ctx.getPackageManager();
        for (String p : requested) {
            try {
                PermissionInfo pi = pm.getPermissionInfo(p, 0);
                if ((pi.protectionLevel & PermissionInfo.PROTECTION_MASK_BASE) != PermissionInfo.PROTECTION_DANGEROUS)
                    continue;
            } catch (PackageManager.NameNotFoundException e) {
                continue;                                  // a permission no one defines on this device
            }
            if (ctx.checkSelfPermission(p) != PackageManager.PERMISSION_GRANTED) missing.add(p);
        }
        return missing;
    }

    /**
     * Asks for the declared dangerous permissions the original target got at install time. Asked from the
     * first activity of each process, as soon as it is created; the platform itself stops showing the dialog
     * for a permission the user has refused for good.
     */
    static void permissions(Context ctx, List<String> out) throws PackageManager.NameNotFoundException {
        final Context app = ctx.getApplicationContext() != null ? ctx.getApplicationContext() : ctx;
        PackageInfo pi = app.getPackageManager().getPackageInfo(app.getPackageName(), PackageManager.GET_PERMISSIONS);
        List<String> all = missingDangerous(app, pi.requestedPermissions);
        // Only what a game plays with (PermissionPolicy): ads/analytics permissions get no dialog.
        final List<String> missing = PermissionPolicy.worthAsking(all, app.getApplicationInfo().targetSdkVersion);
        if (missing.isEmpty()) {
            say(out, "shim " + PERMISSIONS + ": nothing worth asking (missing, not asked: " + all + ")");
            return;
        }
        if (!(app instanceof Application)) {
            say(out, "shim " + PERMISSIONS + " FAILED: no Application to watch for the first activity; missing " + missing);
            return;
        }
        say(out, "shim " + PERMISSIONS + ": will ask at the first activity for " + missing);
        ((Application) app).registerActivityLifecycleCallbacks(new Lifecycle() {
            boolean asked;
            @Override public void onActivityCreated(Activity a, Bundle b) {
                if (asked) return;
                asked = true;
                try {
                    List<String> still = missingDangerous(a, missing.toArray(new String[0]));
                    // Once per install: a refused permission is not asked again, since the dialog (even one the
                    // platform closes unseen) counts as the player leaving, and some games quit on that.
                    android.content.SharedPreferences asks = a.getSharedPreferences("rb-permissions", Context.MODE_PRIVATE);
                    for (java.util.Iterator<String> i = still.iterator(); i.hasNext(); ) {
                        if (asks.getBoolean(i.next(), false)) i.remove();
                    }
                    if (still.isEmpty()) return;
                    android.content.SharedPreferences.Editor edit = asks.edit();
                    for (String p : still) edit.putBoolean(p, true);
                    edit.commit();
                    a.requestPermissions(still.toArray(new String[0]), PERMISSION_REQUEST);
                    Log.i(TAG, "shim " + PERMISSIONS + ": asked " + still + " from " + a.getClass().getName());
                } catch (Throwable t) {
                    Log.i(TAG, "shim " + PERMISSIONS + " FAILED: " + t);
                }
            }
        });
    }

    /** Empty ActivityLifecycleCallbacks to override from. */
    static class Lifecycle implements Application.ActivityLifecycleCallbacks {
        @Override public void onActivityCreated(Activity a, Bundle b) {}
        @Override public void onActivityStarted(Activity a) {}
        @Override public void onActivityResumed(Activity a) {}
        @Override public void onActivityPaused(Activity a) {}
        @Override public void onActivityStopped(Activity a) {}
        @Override public void onActivitySaveInstanceState(Activity a, Bundle b) {}
        @Override public void onActivityDestroyed(Activity a) {}
    }
}
