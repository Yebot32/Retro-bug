// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// From target 34 registerReceiver must say whether the receiver is exported. A game written earlier never does, and
// before Android 14 every such receiver was exported, so that is what it gets. Pure Java: host tested.
package com.retrobug.shim;

final class ReceiverFlags {
    private ReceiverFlags() {}

    static final int EXPORTED = 0x2;      // Context.RECEIVER_EXPORTED
    static final int NOT_EXPORTED = 0x4;  // Context.RECEIVER_NOT_EXPORTED

    static int withExport(int flags) {
        return (flags & (EXPORTED | NOT_EXPORTED)) == 0 ? flags | EXPORTED : flags;
    }
}
