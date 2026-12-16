// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.security.MessageDigest;
import java.util.Arrays;
import android.content.DialogInterface;
import android.content.Intent;
import android.net.Uri;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.net.URL;
import java.nio.charset.StandardCharsets;

import javax.net.ssl.HttpsURLConnection;

final class ReleaseUpdate {
    private static final String ENDPOINT = "https://api.github.com/repos/Yebot32/Retro-bug/releases/latest";
    private static final String DOWNLOAD_PATH = "/Yebot32/Retro-bug/releases/download/";

    static final class Result {
        final String tag, notes, digest;
        final Uri download;
        Result(String tag, String notes, Uri download, String digest) {
            this.digest = digest;
            this.tag = tag;
            this.notes = notes;
            this.download = download;
        }
    }

    private boolean checking, manual;
    private long nextCheck;
    private Result pending;

    void check(final LauncherActivity activity, boolean requested) {
        if (requested) {
            manual = true;
            Toast.makeText(activity, "Checking GitHub…", Toast.LENGTH_SHORT).show();
        }
        if (checking || (!requested && android.os.SystemClock.elapsedRealtime() < nextCheck)) return;
        checking = true;
        new Thread(new Runnable() { @Override public void run() {
            try {
                String installed = activity.getPackageManager().getPackageInfo(activity.getPackageName(), 0).versionName;
                Result result = evaluate(latest(), installed);
                activity.runOnUiThread(new Runnable() {
                    @Override public void run() { finish(activity, result, null); }
                });
            } catch (Exception error) {
                String message = error instanceof java.io.IOException && error.getMessage() != null
                        ? error.getMessage() : "Couldn’t verify the GitHub release. Try again later.";
                activity.runOnUiThread(new Runnable() {
                    @Override public void run() { finish(activity, null, message); }
                });
            }
        } }, "retrobug-release-check").start();
    }

    private void finish(LauncherActivity activity, Result result, String error) {
        checking = false;
        nextCheck = android.os.SystemClock.elapsedRealtime() + (error == null ? 21600000L : 300000L);
        if (activity.isFinishing() || activity.isDestroyed()) return;
        boolean requested = manual;
        manual = false;
        pending = result;
        String message = error != null ? error : result.download == null
                ? "Up to date · Latest on GitHub " + result.tag : "Available on GitHub · " + result.tag;
        android.util.Log.i("RetroBugUpdates", message);
        if (requested && (result == null || result.download == null)) {
            Toast.makeText(activity, message, Toast.LENGTH_LONG).show();
        }
        present(activity, requested);
    }

    void present(LauncherActivity activity, boolean requested) {
        if (pending == null || pending.download == null || !activity.hasWindowFocus()
                || !(requested || activity.atLibrary()) || activity.isFinishing() || activity.isDestroyed()) return;
        Result result = pending;
        pending = null;
        show(activity, result);
    }

    static Result evaluate(JSONObject release, String installed) throws Exception {
        String tag = release.getString("tag_name");
        if (release.optBoolean("draft", true) || release.optBoolean("prerelease", true)
                || version(installed) == null || version(tag) == null)
            throw new java.io.IOException("Couldn’t verify a stable GitHub release.");
        if (!isNewer(installed, tag)) return new Result(tag, "", null, "");
        JSONObject asset = apk(release.optJSONArray("assets"), tag);
        if (asset == null) throw new java.io.IOException("No verified Android download yet. Try again later.");
        return new Result(tag, release.isNull("body") ? "" : release.optString("body"),
                Uri.parse(asset.getString("browser_download_url")), asset.optString("digest"));
    }

    private static void show(final Activity activity, final Result result) {
        AlertDialog.Builder prompt = new AlertDialog.Builder(activity)
                .setTitle("RetroBug " + result.tag)
                .setMessage(result.notes)
                .setNegativeButton("Later", null)
                .setNeutralButton("Download APK", new DialogInterface.OnClickListener() {
                    @Override public void onClick(DialogInterface dialog, int which) {
                        try {
                            activity.startActivity(new Intent(Intent.ACTION_VIEW, result.download));
                        } catch (RuntimeException e) {
                            Toast.makeText(activity, "No browser available to download RetroBug.",
                                    Toast.LENGTH_LONG).show();
                        }
                    }
                });
        if (result.digest.matches("sha256:[a-f0-9]{64}") && activity.getPackageManager().canRequestPackageInstalls()) {
            prompt.setPositiveButton("Update", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface dialog, int which) {
                    update(activity, result);
                }
            });
        }
        prompt.show();
    }

    static void download(Result result, File file) throws Exception {
        HttpsURLConnection connection = (HttpsURLConnection) new URL(result.download.toString()).openConnection();
        connection.setConnectTimeout(15000);
        connection.setReadTimeout(30000);
        connection.setRequestProperty("User-Agent", "RetroBug-Android");
        MessageDigest sha = MessageDigest.getInstance("SHA-256");
        try {
            if (connection.getResponseCode() != 200) throw new IOException("GitHub download failed.");
            try (InputStream in = connection.getInputStream(); FileOutputStream out = new FileOutputStream(file)) {
                byte[] buf = new byte[65536];
                long size = 0;
                for (int n; (n = in.read(buf)) != -1;) {
                    size += n;
                    if (size > 128L * 1024 * 1024) throw new IOException("Update exceeds 128 MB.");
                    sha.update(buf, 0, n);
                    out.write(buf, 0, n);
                }
            }
        } finally {
            connection.disconnect();
        }
        StringBuilder hex = new StringBuilder("sha256:");
        for (byte value : sha.digest()) hex.append(String.format(java.util.Locale.ROOT, "%02x", value & 255));
        if (!result.digest.equals(hex.toString())) throw new IOException("GitHub checksum mismatch.");
    }

    @SuppressWarnings("deprecation") // GET_SIGNATURES supports API 26 and 27.
    static void verifyPackage(PackageInfo installed, PackageInfo next, String tag) throws IOException {
        if (next == null || !installed.packageName.equals(next.packageName)
                || installed.signatures == null || installed.signatures.length == 0
                || !Arrays.equals(installed.signatures, next.signatures))
            throw new IOException("The APK does not match the installed RetroBug signature or package.");
        if (!Arrays.equals(version(tag), version(next.versionName)) || next.versionCode <= installed.versionCode
                || !isNewer(installed.versionName, next.versionName))
            throw new IOException("The APK version or build number is not a valid upgrade.");
    }

    private static void update(final Activity activity, final Result result) {
        final AlertDialog progress = new AlertDialog.Builder(activity)
                .setTitle("Downloading RetroBug " + result.tag)
                .setMessage("Verifying the download before Android opens the installer.")
                .setCancelable(false).show();
        new Thread(new Runnable() {
            @Override public void run() {
                File temp = null;
                try {
                    temp = File.createTempFile("retrobug-", ".apk", activity.getCacheDir());
                    final File apk = temp;
                    download(result, apk);
                    PackageManager pm = activity.getPackageManager();
                    verifyPackage(pm.getPackageInfo(activity.getPackageName(), PackageManager.GET_SIGNATURES),
                            pm.getPackageArchiveInfo(apk.getPath(), PackageManager.GET_SIGNATURES), result.tag);
                    activity.runOnUiThread(new Runnable() {
                        @Override public void run() {
                            if (activity.isDestroyed() || activity.isFinishing()) { apk.delete(); return; }
                            progress.dismiss();
                            RepackInstaller.install(activity, apk, new RepackInstaller.Callback() {
                                @Override public void onStatus(final String line, boolean done) {
                                    if (!done) return;
                                    apk.delete();
                                    activity.runOnUiThread(new Runnable() {
                                        @Override public void run() {
                                            Toast.makeText(activity, line, Toast.LENGTH_LONG).show();
                                        }
                                    });
                                }
                            });
                        }
                    });
                } catch (final Exception error) {
                    if (temp != null) temp.delete();
                    activity.runOnUiThread(new Runnable() {
                        @Override public void run() {
                            if (activity.isDestroyed() || activity.isFinishing()) return;
                            progress.dismiss();
                            new AlertDialog.Builder(activity).setTitle("Update stopped")
                                    .setMessage(error.getMessage()).setPositiveButton("OK", null).show();
                        }
                    });
                }
            }
        }, "retrobug-update-download").start();
    }

    static JSONObject latest() throws Exception {
        HttpsURLConnection connection = (HttpsURLConnection) new URL(ENDPOINT).openConnection();
        connection.setConnectTimeout(8000);
        connection.setReadTimeout(8000);
        connection.setInstanceFollowRedirects(false);
        connection.setUseCaches(false);
        connection.setRequestProperty("User-Agent", "RetroBug-Android");
        connection.setRequestProperty("Accept", "application/vnd.github+json");
        try {
            int status = connection.getResponseCode();
            if (status == 403 || status == 429)
                throw new java.io.IOException("GitHub limited update checks. Try again later.");
            if (status != 200) throw new java.io.IOException("GitHub returned HTTP " + status);
            try (InputStream input = connection.getInputStream(); ByteArrayOutputStream body = new ByteArrayOutputStream()) {
                byte[] buffer = new byte[8192];
                int size;
                while ((size = input.read(buffer)) != -1) {
                    if (body.size() + size > 1_000_000) throw new java.io.IOException("GitHub response too large.");
                    body.write(buffer, 0, size);
                }
                return new JSONObject(new String(body.toByteArray(), StandardCharsets.UTF_8));
            }
        } finally {
            connection.disconnect();
        }
    }

    static boolean isNewer(String installed, String available) {
        long[] local = version(installed);
        long[] remote = version(available);
        if (local == null || remote == null) return false;
        for (int i = 0; i < local.length; i++) {
            if (remote[i] != local[i]) return remote[i] > local[i];
        }
        return false;
    }

    private static long[] version(String tag) {
        if (tag == null || !tag.matches("v?[0-9]+\\.[0-9]+\\.[0-9]+")) return null;
        String[] pieces = (tag.startsWith("v") ? tag.substring(1) : tag).split("\\.");
        try {
            return new long[] {Long.parseLong(pieces[0]), Long.parseLong(pieces[1]), Long.parseLong(pieces[2])};
        } catch (NumberFormatException e) {
            return null;
        }
    }

    private static JSONObject apk(JSONArray assets, String tag) {
        if (assets == null) return null;
        for (int i = 0; i < assets.length(); i++) {
            JSONObject asset = assets.optJSONObject(i);
            if (asset == null || !"uploaded".equals(asset.optString("state"))) continue;
            String name = asset.optString("name");
            String lower = name.toLowerCase(java.util.Locale.ROOT);
            if (!(lower.startsWith("retrobug") || lower.equals("rbguest-launcher.apk")) || !lower.endsWith(".apk")) {
                continue;
            }
            Uri url = Uri.parse(asset.optString("browser_download_url"));
            if ("https".equals(url.getScheme()) && "github.com".equals(url.getEncodedAuthority())
                    && url.getQuery() == null && url.getFragment() == null && !name.contains("/")
                    && (DOWNLOAD_PATH + tag + "/" + name).equals(url.getPath())) return asset;
        }
        return null;
    }


}
