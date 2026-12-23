// Host tests for DeviceIds: which refusals are the Android 10 device-identifier one.
package com.retrobug.shim;

public class DeviceIdsTest {
    static int checks, failures;

    static void check(boolean ok, String what) {
        checks++;
        if (!ok) { failures++; System.out.println("FAIL " + what); }
    }

    public static void main(String[] args) {
        check(DeviceIds.isRefusal("getDeviceId: The uid 10140 does not meet the requirements to access device identifiers."),
                "the refusal Real Racing 3 hits");
        check(DeviceIds.isRefusal("getSubscriberId: The user 10140 does not meet the requirements to access device identifiers."),
                "the same for the subscriber ID");
        check(!DeviceIds.isRefusal("Neither user 10140 nor current process has android.permission.CALL_PHONE."),
                "other refusals stay");
        check(!DeviceIds.isRefusal(null), "no message: stays");
        System.out.println("DeviceIdsTest: " + checks + " checks, " + failures + " failures");
        if (failures > 0) System.exit(1);
    }
}
