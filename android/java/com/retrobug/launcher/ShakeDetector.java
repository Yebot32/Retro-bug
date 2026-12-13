// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
package com.retrobug.launcher;

/** Three quick, alternating accelerations. Ignore gravity, a single bump and slow turns. */
final class ShakeDetector {
    private float gx, gy, gz, px, py, pz;
    private long lastSample, lastPeak;
    private int peaks;

    void reset() {
        lastSample = lastPeak = 0;
        peaks = 0;
    }

    boolean sample(long ms, float x, float y, float z) {
        long dt = ms - lastSample;
        if (lastSample == 0 || dt > 300 || dt <= 0) {
            gx = x; gy = y; gz = z;
            peaks = 0;
            lastSample = ms;
            return false;
        }
        lastSample = ms;
        float blend = dt / (185f + dt);
        gx += (x - gx) * blend;
        gy += (y - gy) * blend;
        gz += (z - gz) * blend;
        x -= gx; y -= gy; z -= gz;
        if (ms - lastPeak > 340) peaks = 0;
        float strength = x*x + y*y + z*z;
        if (strength < 81f) return false;
        if (peaks > 0 && (ms - lastPeak < 65 || x*px + y*py + z*pz > -0.4f * strength)) return false;
        px = x; py = y; pz = z;
        lastPeak = ms;
        if (++peaks < 3) return false;
        reset();
        return true;
    }
}
