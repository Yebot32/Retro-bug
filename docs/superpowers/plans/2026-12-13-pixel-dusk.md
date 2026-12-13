# Pixel dusk implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox syntax for tracking.

**Goal** Give RetroBug a quieter, immediately usable library and optional music.

**Architecture** Keep Android views and existing game callbacks. Scope the player to LauncherActivity. The two tasks share launcher and settings code, favouring native execution.

**Tech Stack** Java 8, Android 26+, aapt2, MediaPlayer.

**Spec** [Pixel dusk](../specs/2026-12-13-pixel-dusk-design.md)

## Global constraints

Tablet only. Preserve games, saves and runtime. No new service or network access.

## Review focus

Check narrow layouts, clearing an empty search, filtered taps, saved mute and audio interruption.

## Library and controls

- [x] Check existing library for missing search. Update HoloTheme, GameTile and GameMenu with dusk surfaces, cream type and mint highlights.
- [x] Replace the LauncherActivity boot overlay with a landscape in LibraryScreen. Filter the adapter by title while preserving full game lookup. Group SettingsScreen controls.
- [x] Check tablet and phone widths offscreen on the tablet. Test zero results, clearing search and filtered item identity.

## Music and delivery

- [x] Bundle a short original loop in android/res/raw. Add MenuMusic with focus and lifecycle cleanup and connect SettingsScreen to a saved default-on switch.
- [x] Test pause, focus loss and mute persistence. Run tools/run_java_tests.sh and tools/build_launcher_apk.sh, verify signature and test on the tablet.
