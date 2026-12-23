// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// From target 29 the device ID and subscriber ID are refused with a SecurityException, whatever the player grants. A
// game written earlier (or the ad library inside it) does not expect one there and dies. Pure Java: host tested.
package com.retrobug.shim;

final class DeviceIds {
    private DeviceIds() {}

    static boolean isRefusal(String message) {
        return message != null && message.contains("access device identifiers");
    }
}
