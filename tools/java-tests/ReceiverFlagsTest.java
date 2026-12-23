// Host tests for ReceiverFlags: the export flag an old game's registerReceiver lacks and Android 14 demands.
package com.retrobug.shim;

public class ReceiverFlagsTest {
    static int checks, failures;

    static void check(boolean ok, String what) {
        checks++;
        if (!ok) { failures++; System.out.println("FAIL " + what); }
    }

    public static void main(String[] args) {
        check(ReceiverFlags.withExport(0) == 0x2, "no flags: exported, as before Android 14");
        check(ReceiverFlags.withExport(0x1) == 0x3, "other flags stay");
        check(ReceiverFlags.withExport(0x4) == 0x4, "not-exported stands");
        check(ReceiverFlags.withExport(0x2) == 0x2, "exported stands");
        System.out.println("ReceiverFlagsTest: " + checks + " checks, " + failures + " failures");
        if (failures > 0) System.exit(1);
    }
}
