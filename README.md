<div align="center">

<img src="docs/art/retrobug.svg" width="100%" alt="RetroBug">

**Play your favorite 32-bit Android games on a modern phone or tablet.**

[**Download**](https://github.com/Yebot32/Retro-bug/releases/latest) · [Tested games](docs/compatibility.md) · [Discord](https://discord.gg/hPefjfkkVs)

</div>

Have a favorite game your new phone won’t run? On Android, RetroBug makes a separate copy so you can try it without changing the original.

RetroBug is in preview. Check the [game list](docs/compatibility.md) to see which versions people have played and where others got stuck.

## Play your first game

You’ll need your own game installer (an **APK**) for 32-bit ARM. If the game came with an extra data file (an **OBB**), keep the matching version handy. RetroBug doesn’t include games. Use games you have permission to run.

### Android

For ARM64 phones and tablets running Android 8 or later.

1. Open the [latest release](https://github.com/Yebot32/Retro-bug/releases/latest) and install the file ending in **Android.apk**.
2. In RetroBug, tap **Add games → APK file** and choose your game.
3. Tap **Make playable**. If Android asks, allow RetroBug to install the game copy.
4. Choose **Play** in your library.

If the game asks for a download, open its **Data** tab and choose **Install OBB** to add the matching file.

### iPhone and iPad

Experimental support for ARM64 devices running iOS or iPadOS 15 or later.

1. Download the file ending in **iOS.ipa** from the [latest release](https://github.com/Yebot32/Retro-bug/releases/latest). You’ll need to sign it before installing it.
2. Tap **Add games → Choose APK or OBB**. If you add an OBB, keep its original filename.
3. Tap the game to play. Swipe right from the left edge to return to your library.

## Keep your progress on Android

**Importing a save replaces the progress on that device.** If you’ve already played there, export a backup first.

1. On your old device, open the game’s **Data** tab and choose **Export saves**.
2. Transfer the ZIP to your new device. Leave it zipped.
3. Open the same game in RetroBug and choose **Data → Import saves**. Select the ZIP, then launch the game to check your progress.

Keep the original save and ZIP until you’ve checked. If your progress is missing, **Data → Undo import** restores the previous local save. You can also follow the [save import issue](https://github.com/Yebot32/Retro-bug/issues/1).

## Common questions

<details>
<summary><strong>What if my game isn’t listed?</strong></summary>

It may just be untested. Try it and let us know the game version, your device and the last screen you reached. Even a report that a game stops at the title screen helps. Games split across several APKs and games that need a retired server may not work.

</details>

<details>
<summary><strong>Can I check how smoothly a game runs on Android?</strong></summary>

Turn on **Settings → Gameplay → Performance overlay**, then restart the game to see the frame rate. You can also try a lower render scale in the game’s settings.

</details>

<details>
<summary><strong>How does RetroBug work?</strong></summary>

RetroBug translates older 32-bit ARM instructions as you play. Look for `armeabi-v7a` if your game has several APK versions. On iPhone and iPad, RetroBug also provides some of the Android services games expect. It runs without JIT, though some games still have missing audio or other compatibility issues.

</details>

## Help improve RetroBug

You don’t need to write code to help. [Share a game report or suggest a change](https://github.com/Yebot32/Retro-bug/issues/new/choose), or join us on [Discord](https://discord.gg/hPefjfkkVs) if you’d like a hand getting started.

If you’d like to send a patch, the [contribution guide](CONTRIBUTING.md) covers local tests and how we review pull requests.

<details>
<summary><strong>Build RetroBug from source</strong></summary>

- **Android** · Follow the [Windows build workflow](.github/workflows/build-apk.yml) with Git Bash, JDK 17, Android SDK Platform 36, Build Tools 36.1.0, NDK 28.2.13676358 and CMake 3.31.6.
- **iPhone and iPad** · On macOS, install Xcode, XcodeGen and CMake. Run `tools/build_ios_ipa.sh` to make an unsigned IPA. See the [Apple build workflow](.github/workflows/host-and-ios.yml).

</details>

---

<div align="center">

[Yebot Studios on YouTube](https://www.youtube.com/@Yebot32) · [Support RetroBug](https://www.paypal.com/paypalme/Yebot32) · [Apache 2.0 license](LICENSE)

</div>
