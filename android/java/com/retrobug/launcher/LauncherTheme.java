// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

enum LauncherTheme {
    DUSK("Pixel Dusk", 0xff141528, 0xff141528, 0xff20223b, 0xff303251, 0xff414462,
            0xfffff5dd, 0xffcbcbe2, 0xffa8aac8, 0xffb9e98a, "Mint"),
    KITKAT("KitKat 4.4", 0xff101010, 0xff000000, 0xff212121, 0xff333333, 0xff454545,
            0xffffffff, 0xffdddddd, 0xffbbbbbb, 0xff33b5e5, "Holo blue"),
    OREO("Oreo 8.0", 0xfff5f5f5, 0xffeceff1, 0xffffffff, 0xffe0eaf4, 0xffcfd8dc,
            0xff202124, 0xff455a64, 0xff54636b, 0xff1558b0, "Pixel blue");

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
