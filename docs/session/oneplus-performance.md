# OnePlus 12 performance tests

RetroBug 601 embeds runtime 44. Each converted APK contains its own runtime. Updating only the launcher leaves existing games on their previous runtime.

## Game settings

Use **Guest CPU cores** in the per-game menu. Auto uses One for SpongeBob Game Station and Mighty Micros. All other games default to Device. One exposes one CPU in the guest CPU information files used by Unity. It leaves Android thread scheduling, CPU affinity, graphics resolution and the game timer alone. This can reduce overhead when multiple Unity workers compete for the single guest execution lock.

A manual override requires a rebuilt game that receives settings from the launcher on the same signing device. The tablet-signed Mighty Micros copy on this phone uses its built-in Auto profile. The launcher retains the signature check on settings access.

## Runtime changes

The AArch64 dispatcher caches 16,384 full A32 location descriptors and their block addresses. Each entry is 16 bytes. It checks halt and budget before lookup and clears cached targets on invalidation and full resets. The ARM64 memory and coprocessor callbacks now load the 32-bit halt field at its actual width. An indirect Thumb branch test verifies that a rewritten target is visible after invalidation.

The OnePlus CPU differential suite passed 1,059 checks. The launcher host suite passed 792 checks, including default settings, invalid core choices and serialization.

## Measurements

Android SurfaceFlinger presentation timestamps from the game SurfaceView were sampled every 1.5 seconds for ten intervals. The reported FPS is the number of distinct presentation intervals divided by elapsed time. Frame times are in milliseconds. The first Run obstacle is stationary while waiting for a swipe. The chase is moving, with differences in traffic between passes. Treat its comparison as approximate.

The original copies used runtime 41 for SpongeBob and 38 for Mighty Micros. Runtime 42 tested the branch cache on its own at a different obstacle, so its sample is exploratory. Runtime 43 added automatic worker profiles. Runtime 44 adds the manual override and retains those defaults.
The Batcave samples (micros) show no material change in displayed FPS. During the Batman chase (mm-drive), the two updated samples fall on either side of the baseline. The graphics logs show about 181 draw calls per swap during one sample and 217 during the next. The slow frame times persisted. Do not infer a consistent improvement for this game from the higher of those two readings.

The Run measurements use the first left-swipe prompt, except for the cache-only experiment. The game received and acted on the swipe after measurement. No render-scale reduction was used. Entries named after and after2 are runtime 43. A 44 suffix identifies the final build.

## OnePlus 12 vector math experiment, December 12

The local candidate shares one FPCR switch across consecutive A32 NEON add, multiply, subtract and comparison operations. It restores scalar controls before other operations and at the end of the block. Both devices passed 1,070 CPU checks, including a mixed NEON and scalar VFP rounding test.

The optional `rb_exec_tier_diff_tests --neon-bench` probe executes six vector operations for 500,000 iterations. On Tab S9, two warmups followed by 11 samples per pass in control / candidate / candidate / control order gave medians of 24.07 ms and 7.24 ms. The control was built with batching disabled. This measures a deliberately vector-heavy loop.

| Mighty Micros chase, full scale | FPS by 16-second sample | Median frame | 95th percentile |
| --- | --- | --- | --- |
| Runtime 44 | 14.66, 13.85 | 66.3 ms | 99.4 ms |
| Runtime 44 with candidate native library | 14.49, 14.57, 13.92, 14.57 | 66.3 ms | 99.4 ms |

Traffic and distances varied. The chase results overlap. No repeatable gameplay improvement was established. The test copy used the same package, certificate and runtime stamp as 44, with the native library replaced for comparison. The original APK was verified by hash and retained for rollback. The OnePlus dropped off ADB while opening Stage Mode on the original SpongeBob runtime 44. No new Run measurements were captured. The SpongeBob candidate was signed but never installed.

## December 13: Run tutorial and OpenSL audio

Game Station 4.9.0 on the OnePlus 12 sometimes missed the first left-arrow trigger on a cold start. With no swipe it reached the second prompt in the center lane. Following its right arrow then put the player at the right edge with another right arrow ahead. The game requires a successful lane change to dismiss that prompt.

The converter checks the original package, Unity settings path, length and SHA-256 before limiting the maximum simulation step from 333 ms to 60 ms in the converted copy. This affects the matching build across modes. Time scale remains 1 and the fixed physics interval remains 20 ms. A long stall can slow the simulation while it catches up. No source APK or save edit is involved.

The runtime marks OpenSL guest callbacks waiting for the guest lock and lets the holder yield at a synchronized boundary. Queue order remains FIFO. The adaptive build checks for waiting audio every 1,024 guest instructions during cold translation, returning to ordinary execution after one million instructions without new translations.

Each row is one cold process launch. Android AudioFlinger reported these cumulative missed frames on the game's 48 kHz track at the last sample before 90 seconds. The counter includes loading. It does not directly measure audible glitches. The samples were taken sequentially under varying conditions. FPS at a missed arrow is not comparable to FPS at the intended prompt.

| Configuration | Missed audio frames | Tutorial observation |
| --- | ---: | --- |
| Vector optimization only | 198,720 | First left arrow appeared |
| Early handoff | 159,168 | First left arrow appeared |
| Handoff and 8,192-instruction checkpoints | 68,928 | First trigger skipped |
| Handoff and 1,024-instruction checkpoints | 57,600 | First trigger skipped |
| 1,024-instruction checkpoints and simulation cap | 49,920 | Left, right, right, left and jump all advanced to the slide prompt |

The first capped run measured 22.18 and 22.27 FPS at full resolution. The missed-frame count stayed at 49,920 from stage entry through the five gestures. The first adaptive run ended before the comparison finished and is excluded.

Both devices passed 1,076 CPU checks and 778 guest thread checks. The PC passed 795 Java checks. The launcher time setting was also verified offline against the actual game asset and a separate test copy, including rejection of unrelated packages, unrelated paths and a repeated edit.

### Adaptive build verification on December 13

The OnePlus ran the signed in-place Game Station 4.9.0 test copy. Its native library matched local launcher 602 byte for byte. The converted test copy still reports the old manifest stamp because the trial replaced the native library and Unity timing asset directly. Launcher 602 is a local debug build. The launcher on the phone was left alone.

The second adaptive cold launch had an interruption in the USB screen capture before stage selection. The game stayed alive. The route resumed in the same process at the stage menu. Because of this gap, exclude this run from the fixed 90-second comparison above.

- First left prompt at full scale measured 24.69 and 24.59 FPS. Both 95th-percentile frame intervals were 49.7 ms.
- The 14 inputs were left, right, right, left, jump, slide, left, jump, slide, right, jump, right, slide, left. The counter reached 129 and the tutorial reached CLEAR. Stage 1-1 opened next.
- Two moving samples from Stage 1-1 measured 18.62 FPS (95th percentile 82.9 ms) and 26.40 FPS (66.3 ms). There is no matched moving baseline for this stage.
- The same track showed 87,360 missed audio frames in the lobby, 93,312 at the first prompt and still 93,312 at CLEAR. During the transition to Stage 1-1 it rose to 96,768, then held through both moving samples. Volume was low or muted for part of the session. No listening test was performed.
- Performance remains variable. Retest with more cold starts, including slower devices. Do not generalize the Unity time step override beyond the verified settings hash.
