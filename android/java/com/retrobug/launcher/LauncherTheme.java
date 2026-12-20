// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

enum LauncherTheme {
    DUSK("Pixel Dusk", 0xff141528, 0xff141528, 0xff20223b, 0xff303251, 0xff414462,
            0xfffff5dd, 0xffcbcbe2, 0xffa8aac8, 0xffb9e98a, "Mint"),
    KITKAT("KitKat 4.4", 0xff311a49, 0xff170f2c, 0xff40265a, 0xff563770, 0xff795395,
            0xfffff1da, 0xffffd4c3, 0xffdabedf, 0xffffae86, "Sunset"),
    OREO("Oreo 8.0", 0xff073449, 0xff061829, 0xff11465a, 0xff1a5a6d, 0xff32778a,
            0xfffff3d6, 0xffc5eee9, 0xffa7d3dc, 0xff74f4cf, "Seafoam");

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
