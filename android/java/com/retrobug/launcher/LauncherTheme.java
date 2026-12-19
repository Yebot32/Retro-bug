// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

enum LauncherTheme {
    DUSK("Pixel Dusk", 0xff141528, 0xff141528, 0xff20223b, 0xff303251, 0xff414462,
            0xfffff5dd, 0xffcbcbe2, 0xffa8aac8, 0xffb9e98a, "Mint"),
    KITKAT("KitKat", 0xff45151f, 0xff1e1015, 0xff51282b, 0xff6a3437, 0xff935256,
            0xfffff1d7, 0xffffd3b8, 0xffe4b4a8, 0xffff9888, "Cherry"),
    OREO("Oreo", 0xff102a56, 0xff080f20, 0xff193457, 0xff264976, 0xff45688f,
            0xfffffbed, 0xffcde6ff, 0xffa8c7e7, 0xff77dcff, "Glacier");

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
