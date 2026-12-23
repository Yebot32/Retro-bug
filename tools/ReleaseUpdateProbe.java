// Run with Android app_process and the launcher APK on the class path.
package com.retrobug.launcher;

import org.json.JSONObject;
import android.content.pm.PackageInfo;
import android.content.pm.Signature;

public final class ReleaseUpdateProbe {
    private static void verify(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    private static PackageInfo sample(String name, String version, int code, String signature) {
        PackageInfo pkg = new PackageInfo();
        pkg.packageName = name;
        pkg.versionName = version;
        pkg.versionCode = code;
        pkg.signatures = new Signature[] { new Signature(signature) };
        return pkg;
    }

    public static void main(String[] args) throws Exception {
        PackageInfo installed = sample("com.retrobug.launcher", "0.1.2", 574, "aa");
        ReleaseUpdate.verifyPackage(installed, sample(installed.packageName, "0.1.3", 644, "aa"), "v0.1.3");
        for (PackageInfo wrong : new PackageInfo[] {
                sample("different.package", "0.1.3", 644, "aa"),
                sample(installed.packageName, "0.1.3", 644, "bb"),
                sample(installed.packageName, "0.1.3", 574, "aa"),
                sample(installed.packageName, "0.1.4", 644, "aa") }) {
            try {
                ReleaseUpdate.verifyPackage(installed, wrong, "v0.1.3");
                throw new AssertionError("invalid APK accepted");
            } catch (java.io.IOException expected) { }
        }
        System.out.println("Package, signing identity, tag and build checks passed");
        JSONObject live = ReleaseUpdate.latest();
        String tag = live.getString("tag_name");
        String url = ReleaseUpdate.evaluate(live, "0.1.1").download.toString();
        System.out.println("Live GitHub " + tag + " from 0.1.1 -> " + url);
        java.io.File file = new java.io.File(args[0]);
        ReleaseUpdate.download(ReleaseUpdate.evaluate(live, "0.1.1"), file);
        System.out.println("Verified GitHub APK checksum, bytes=" + file.length());
        verify(ReleaseUpdate.evaluate(live, tag).download == null);
        System.out.println("From 0.1.3 -> " + ReleaseUpdate.evaluate(live, "0.1.3").download);
        String sample = live.toString().replace(tag, "v0.1.3");
        JSONObject next = new JSONObject(sample);
        verify(ReleaseUpdate.evaluate(next, "0.1.2").download.toString().equals(url.replace(tag, "v0.1.3")));
        verify(ReleaseUpdate.evaluate(next, "0.1.3").download == null);
        verify(ReleaseUpdate.evaluate(next, "0.1.4").download == null);
        verify(ReleaseUpdate.isNewer("0.1.3", "v0.1.10"));
        for (String key : new String[] {"draft", "prerelease", "assets", "url"}) {
            JSONObject bad = new JSONObject(sample);
            if ("assets".equals(key)) bad.remove(key);
            else if ("url".equals(key)) bad = new JSONObject(sample.replace("github.com", "example.org"));
            else bad.put(key, true);
            try {
                ReleaseUpdate.evaluate(bad, "0.1.2");
                throw new AssertionError(key);
            } catch (java.io.IOException expected) { }
        }
        System.out.println("Android GitHub release checks passed");
    }
}
