# RetroBug iOS v0.1.4 — session notes

## State (2026-12-20)
- Authority tree: `build/release-v012-src`, branch `ios/v0.1.4` (from `codex/ipad-0622` @ a8142d8, v0.1.3/644).
- Pushed to origin. NOT merged to main, nothing published.
- iPad: iPad13,17 / iPadOS 27.2, USB paired. RetroBug 0.1.3 (644) installed via Sideloadly.
  Games present incl. FN Skittles, Gumball, Mighty Micros, Android KitKat.
- Console: `build/ios-unity/ios-tools/Scripts/python.exe tools/retrobug_ipad.py <status|games|screen|launch|log|...>`
- CI: `.github/workflows/host-and-ios.yml` is `workflow_dispatch` only (macOS 10x billing).
  `gh` is NOT logged in on this PC; git push works via credential manager. CI must be
  dispatched manually from the Actions tab (or `gh auth login` first). Then download IPA
  artifact and install via Sideloadly (Windows) — never uninstall RetroBug first.

## Done
- `49d100e` Ported Android shadow-page cache (96ca35d, stage 699->24 ms/10 s on Tab S9)
  to iOS `platform/ios/ios_host.cpp`: glMapBufferRange stages via parked-shadow reuse
  keyed (target, offset, len, access); glUnmapBuffer parks instead of freeing; reuse
  re-initialises (driver copy on READ, zeroed otherwise). OES mapbuffer NOT ported
  (no symbol evidence on iOS). No other files changed.

## Next
1. Dispatch host-and-ios workflow on ios/v0.1.4 (skip_ipa=false). Verify Linux host
   lane + iOS compile + IPA artifact.
2. Sideloadly install IPA over 0.1.3. Tier I default (ctor_tier=1, enable_jit=false;
   JIT only via MAP_JIT probe + runtime_jit).
3. Live-screenshot test FN Skittles vs Skittles + Gumball to actual controllable
   gameplay (not splash/menu). Confirm screenshots are live, not frozen Fruit Ninja
   startup image. Check logs for staging/unmap errors.
4. Then: ArmBat review for iOS-relevant items; Android->iOS parity gaps (mascot,
   themes); optional JIT test via StikDebug only after Tier I baseline is green.

## Parity audit (read-only, 2026-12-20, while CI blocked)
- iOS UI already has Pixel Dusk (Assets dusk.png, Holo.swift, LauncherView) and
  interactive mascot (MascotScene.mm, BugBanner.swift). No obvious theme/mascot gap.
- Android-ahead, not yet on iOS: guest-CPU-core setting (Android-only launcher UI,
  GameMenu.java) and inotify emulation (Linux-only syscall; iOS equivalent would be
  kqueue-based, not a direct port). Lower priority than verifying shadow-cache build.
- ArmBat (dima-xd/armbat): Android-focused (bionic userland, own ELF32 loader).
  Previously reviewed per docs/compatibility.md; nothing iOS-specific surfaced in
  README snippets. Re-check its syscall/procfs handling only if a game needs it.

## Build (2026-12-20)
- CI run 50623338915 (host-and-ios #287, branch ios/v0.1.4 @ a6c61de): SUCCESS, 9m23s.
  All 4 jobs green: Linux host, macOS platform seam, iOS arm64 compile, unsigned IPA.
  (Shadow-cache port compiles cleanly on arm64.)
- Artifact RetroBug-unsigned-ipa (5,382,926 bytes), sha256 ace998c148f523ebe41244f077bf3c19e17aa78cadb03bfeba2ed9eb7eef3b07 (matches GitHub).
  Local copy: build/ipa-v014/RetroBug-unsigned.ipa (Payload/RetroBug.app, 0.1.3/644, com.retrobug.ios).
- NOTE: version still 0.1.3/644 (no version bump yet — consolidation/version step pending).
  Next: Sideloadly install OVER 0.1.3 (do not uninstall), then Tier I live tests:
  FN Skittles + Gumball to controllable gameplay.

## Compat sweep (2026-12-20, build 7220afb / 0.1.3-644, Tier I)
Harness: build/compat_test.py (launch -> wait -> ASCII screenshot analysis -> fps -> saved per-game log in build/compat-logs/).
- WORKING: Android KitKat (61 fps, AOT), Blocky Roads (~39 fps), Gumball (~41 fps, input OK).
- BLACK / fault (last-session log analysis):
  * Unity JNI fault "0x0 is not a method" in nativeRender/nativeInitGraphics: Among Us,
    Teeny Titans 2, OREO, Gumball Party. Missing host-Java members (Scanner,
    Intent.addCategory, Process.setThreadPriority, analytics...).
  * "no bootstrap for this native surface": Angry Birds (go) (Rovio libABK), Cars (Gameloft),
    SMB Bounce (PlayN), Tap Tap 4, Wheres My Mickey (Disney).
  * Slow init, no error yet: Rolling Sky (shader compile, 120 s), SpongeBob.
  * FN Skittles: HalfBrick stall pre-first-frame; KeyStore "no method" + .tex probing.
- FIX (89eab77, pushed): JNI lookup misses hand out no-op stub IDs (calls return
  defaults, constructors return fresh empty object) + miss exception cleared.
  CI run 50635853347 SUCCESS. IPA: build/ipa-v014-jni-stub/RetroBug-unsigned.ipa
  (sha256 ce3dd4a8...). NOT YET INSTALLED on iPad (log header still 7220afb as of
  last check). Next: Sideloadly install, verify header 89eab77, retest the four
  JNI-fault games + Mighty Micros + long Rolling Sky. Then "no bootstrap" engines
  and HalfBrick KeyStore.
