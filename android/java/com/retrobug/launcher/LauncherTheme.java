// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

enum LauncherTheme {
    DUSK("Pixel Dusk", 0xff141528, 0xff141528, 0xff20223b, 0xff303251, 0xff414462,
            0xfffff5dd, 0xffcbcbe2, 0xffa8aac8, 0xffb9e98a, "Mint"),
    KITKAT("KitKat 4.4", 0xffb40922, 0xff3e0916, 0xff54221f, 0xff792032, 0xffab5350,
            0xfffff8ea, 0xffffdfcc, 0xffffd4bc, 0xffffda88, "Wafer"),
    OREO("Oreo 8.0", 0xff0754ad, 0xff071633, 0xff191c2a, 0xff11376c, 0xff466791,
            0xfff8fcff, 0xffd6ecff, 0xffc6ddf9, 0xffa9ef77, "Hero green");

    final String label, accentName;
    final int bg, bottom, panel, raised, divider, text, secondary, hint, accent;

    LauncherTheme(String label, int bg, int bottom, int panel, int raised, int divider,
                  int text, int secondary, int hint, int accent, String accentName) {
        this.label = label;
        this.bg = bg;
        this.bottom = bottom;
        this.panel = panel;
        this.raised = raised;
        this.divider = divider;
        this.text = text;
        this.secondary = secondary;
        this.hint = hint;
        this.accent = accent;
        this.accentName = accentName;
    }

    static LauncherTheme from(String name) {
        for (LauncherTheme t : values()) if (t.name().equals(name)) return t;
        return DUSK;
    }

    String accentKey() { return this == DUSK ? "accent" : "accent_" + name(); }
}
