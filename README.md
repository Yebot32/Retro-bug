<div align="center">

<img src="file_0000000033448211bbdb620eed523634.png" width="460" alt="RetroBug">

# RetroBug

Play older 32-bit Android games on modern ARM64 devices.

[**Download the latest release**](https://github.com/Yebot32/Retro-bug/releases/latest) · [Game compatibility](docs/compatibility.md) · [Contribute](CONTRIBUTING.md) · [Discord](https://discord.gg/hPefjfkkVs)

</div>

RetroBug translates ARMv7 code while a game runs. On Android, it creates a separate, installable copy of the game so you can keep the original. On iPhone and iPad, an experimental runtime provides the Android services that supported games need.

RetroBug is in developer preview. Compatibility depends on the exact game version, device and operating system. Check the [compatibility log](docs/compatibility.md) to see which games have reached a playable level and where others stop.

## Get started

Bring your own 32-bit ARM game APK (`armeabi-v7a`) and any required data files. Use games you have permission to run. RetroBug does not include games.

### Android

1. Install the [Android APK](https://github.com/Yebot32/Retro-bug/releases/latest) on an ARM64 device running Android 8.0 or later.
2. Open RetroBug, tap **Add APK** and select your game.
3. Choose **Make playable** and follow Android’s installation prompts. Allow RetroBug to install the converted copy when prompted.
4. Launch the game from the library. If it needs an expansion file, use the OBB that matches your APK version.

To check frame rates, turn on **Settings → Gameplay → Performance overlay** and restart the game. You can also adjust CPU mode and render scale in the game’s settings.

### iPhone and iPad

1. Download the [unsigned IPA](https://github.com/Yebot32/Retro-bug/releases/latest), sign it and install it on an ARM64 device running iOS or iPadOS 15 or later.
2. Choose **Add games → Choose APK or OBB**. Keep the original Android filenames for expansion files.
3. Tap the game to start. Swipe right from the left edge to return to the library.

The interpreter works without JIT. A matching ahead-of-time profile can speed up supported versions. Some Android APIs and audio features are still incomplete.

## Moving saves on Android

Use the converted game’s **Data** tab to export a ZIP. Keep the original device and backup intact until you have opened the game and verified your progress on the destination. Import replaces local progress. A [cross-device import problem](https://github.com/Yebot32/Retro-bug/issues/1) has been reported.

## Help improve RetroBug

A useful compatibility report can be as simple as the game version, your device and the last screen you reached. Split APKs and games that rely on retired servers may still fail.

- [Report a bug or propose a change](https://github.com/Yebot32/Retro-bug/issues/new/choose)
- [Read the contribution guide](CONTRIBUTING.md) for local checks and the pull request process.
- [Build Android](.github/workflows/build-apk.yml) on Windows with Git Bash, JDK 17, Android SDK Platform 36, Build Tools 36.1.0, NDK 28.2.13676358 and CMake 3.31.6.
- [Build iOS](.github/workflows/host-and-ios.yml) on macOS with Xcode, XcodeGen and CMake. Run `tools/build_ios_ipa.sh` to produce an unsigned IPA.

## Community

Join [Yebot Studios on Discord](https://discord.gg/hPefjfkkVs) for support and development discussions, watch [Yebot32 on YouTube](https://www.youtube.com/@Yebot32), or [support the project](https://www.paypal.com/paypalme/Yebot32).

RetroBug is available under the [Apache License 2.0](LICENSE).
