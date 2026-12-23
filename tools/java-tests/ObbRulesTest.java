// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// Host tests for ObbRules: the name an OBB gets in the converted copy's own OBB folder (Android/obb/<pkg>.rb/), where a
// game that builds the path from getPackageName() looks for it.
package com.retrobug.launcher;

public class ObbRulesTest {
    static int checks = 0, failures = 0;

    static void check(boolean ok, String what) {
        checks++;
        if (!ok) { failures++; System.out.println("FAIL: " + what); }
    }

    static void eq(String got, String want, String what) {
        check(want.equals(got), what + ": got " + got + ", want " + want);
    }

    public static void main(String[] a) {
        String p = "com.turner.fcallstars";
        check(ObbRules.wrongGame("main.1.com.other.obb", p, p + ".rb"), "reject another game's raw OBB");
        check(!ObbRules.wrongGame("patch.2." + p + ".rb.obb", p, p + ".rb"), "accept the copy's OBB");
        check(!ObbRules.wrongGame("data.obb", p, p + ".rb"), "accept a custom filename");
        eq(ObbRules.copyName("main.45.com.turner.fcallstars.obb", p, 45, p + ".rb"), "main.45.com.turner.fcallstars.rb.obb", "main OBB renamed");
        eq(ObbRules.copyName("patch.46.com.turner.fcallstars.obb", p, 45, p + ".rb"), "patch.46.com.turner.fcallstars.rb.obb", "patch OBB keeps its own version");
        eq(ObbRules.copyName("10.com.sega.sonicracing.obb", "com.sega.sonicracing", 10, "com.sega.sonicracing.rb"), "10.com.sega.sonicracing.rb.obb",
                "a game's own naming keeps its shape");
        eq(ObbRules.copyName("MAIN.45.com.turner.fcallstars.OBB", p, 45, p + ".rb"), "MAIN.45.com.turner.fcallstars.rb.obb", "case of .obb");
        eq(ObbRules.copyName("fcallstars-data.obb", p, 45, p + ".rb"), "main.45.com.turner.fcallstars.rb.obb",
                "a file named otherwise becomes the game's main OBB");
        eq(ObbRules.copyName("main.45.com.other.game.obb", p, 45, p + ".rb"), "main.45.com.turner.fcallstars.rb.obb",
                "another game's OBB name is not kept");
        check(ObbRules.isObb("main.1.a.b.obb") && ObbRules.isObb("X.OBB") && !ObbRules.isObb("game.apk") && !ObbRules.isObb(null),
                "isObb");
        check(ObbRules.isObb("main.1.a.b.obb") && !ObbRules.belongsTo("main.1.com.other.obb", p)
                && ObbRules.belongsTo("main.45.com.turner.fcallstars.obb", p), "belongsTo: an original's own OBB names it");
        eq(ObbRules.copyName("main.45.com.turner.fcallstars.obb", p, 45, p + ".compat.rb"),
                "main.45.com.turner.fcallstars.compat.rb.obb", "the OBB follows the alternate copy");
        eq(ObbRules.requiredMainName("com.sega.ssasr", 20, "com.sega.ssasr.rb"),
                "main.20.com.sega.ssasr.rb.obb", "All-Stars Racing's known main expansion");
        eq(ObbRules.requiredMainName("com.sega.sonic.transformed", 113531960, "com.sega.sonic.transformed.rb"),
                "main.111545628.com.sega.sonic.transformed.rb.obb", "Transformed's native expansion version");
        eq(ObbRules.copyName("main.113531960.com.sega.sonic.transformed.obb",
                "com.sega.sonic.transformed", 113531960, "com.sega.sonic.transformed.rb"),
                "main.111545628.com.sega.sonic.transformed.rb.obb", "Transformed's previously imported expansion");
        eq(ObbRules.requiredMainName("com.fanta.fruitslam", 18, "com.fanta.fruitslam"),
                "main.18.com.fanta.fruitslam.obb", "Fruit Slam 2 original expansion");
        check(ObbRules.requiredMainName("com.sega.sonic.transformed", 111545628, "com.sega.sonic.transformed.rb") == null,
                "an unverified version keeps generic expansion handling");
        String racing = "com.sega.ssasr";
        String expansion = "main.20." + racing + ".obb";
        eq(ObbRules.archiveName(expansion, racing, 20), expansion, "a flat game-data ZIP");
        eq(ObbRules.archiveName("Android/obb/" + racing + "/" + expansion, racing, 20),
                expansion, "an Android folder backup");
        eq(ObbRules.archiveName(racing + "/patch.21." + racing + ".obb", racing, 20),
                "patch.21." + racing + ".obb", "the patch can use a separate version");
        check(ObbRules.archiveName("main.19." + racing + ".obb", racing, 20) == null,
                "a known title rejects a mismatched main expansion");
        check(ObbRules.archiveName("main.20.com.other.game.obb", racing, 20) == null,
                "another game's expansion is skipped");
        check(ObbRules.archiveName("Android/obb/com.other.game/" + expansion, racing, 20) == null,
                "a contradictory package folder is skipped");
        check(ObbRules.archiveName("../" + racing + "/" + expansion, racing, 20) == null
                && ObbRules.archiveName("C:\\games\\" + expansion, racing, 20) == null,
                "unsafe ZIP entry paths are skipped");
        System.out.println("ObbRulesTest: " + checks + " checks, " + failures + " failures");
        System.exit(failures == 0 ? 0 : 1);
    }
}
