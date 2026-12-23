<div align="center">

<img src="docs/art/retrobug.svg" width="100%" alt="RetroBug">

### Play your favorite 32-bit Android games on a modern phone or tablet

[**⬇ Download**](https://github.com/Yebot32/Retro-bug/releases/latest) &nbsp;·&nbsp; [**Tested games**](docs/compatibility.md) &nbsp;·&nbsp; [**Discord**](https://discord.gg/hPefjfkkVs)

</div>

<br>

Has your new phone left an old favorite behind? RetroBug helps you play it again. On Android it makes a separate copy, so your original game stays as it was.

> [!NOTE]
> RetroBug is in preview. Not every game works yet, so check the [tested games](docs/compatibility.md) first.

## 📥 Download

| Store | Devices | Status |
| --- | --- | --- |
| **GitHub** | Android, iPhone and iPad | ✅ [Get the latest release](https://github.com/Yebot32/Retro-bug/releases/latest) |
| **Google Play** | Android | ⏳ Coming soon |
| **App Store** | iPhone and iPad | ⏳ Coming soon |

## 🎮 Get started

Bring your own game: a 32-bit ARM **APK**, plus its **OBB** data file if it has one. RetroBug doesn’t include games, so use ones you have permission to run.

### Android

*Android 8 or later, on a 64-bit ARM device*

1. Install the **Android.apk** file from the [latest release](https://github.com/Yebot32/Retro-bug/releases/latest).
2. Tap **Add games → APK file** and choose your game.
3. Tap **Make playable**, and allow the install if Android asks.
4. Tap **Play**.

Game asking for a download? Open its **Data** tab and choose **Install OBB**.

### iPhone and iPad

*Experimental · iOS or iPadOS 15 or later, on a 64-bit ARM device*

1. Sign and install the **iOS.ipa** file from the [latest release](https://github.com/Yebot32/Retro-bug/releases/latest).
2. Tap **Add games → Choose APK or OBB**. Keep an OBB’s original filename.
3. Tap your game to play. Swipe from the left edge to go back.

## 💾 Move your saves (Android)

> [!WARNING]
> Importing **replaces** the progress on that device. Export a backup first if you’ve already played there.

1. On the old device, open the game’s **Data** tab and choose **Export saves**.
2. On the new device, choose **Data → Import saves** and pick the ZIP (don’t unzip it).
3. Launch the game and check your progress.

Keep the original save and ZIP until you’ve checked. **Data → Undo import** brings back the previous save. Having trouble? See the [save import issue](https://github.com/Yebot32/Retro-bug/issues/1).

## ❓ Questions

<details>
<summary><strong>My game isn’t listed</strong></summary>
<br>

It may just be untested. Try it, then tell us the game version, your device and the last screen you reached. Games split across several APKs, or that need a retired server, may not work.

</details>

<details>
<summary><strong>How do I check or improve performance on Android?</strong></summary>
<br>

Turn on **Settings → Gameplay → Performance overlay** and restart the game to see the frame rate. You can also lower the render scale in the game’s settings.

</details>

<details>
<summary><strong>How does it work?</strong></summary>
<br>

RetroBug translates old 32-bit ARM code as you play (look for `armeabi-v7a` if a game has several APK versions). On iPhone and iPad it also provides some of the Android services games expect. It runs without JIT there, though some games still have missing audio or other issues.

</details>

## 🤝 Help out

No code needed: [share a game report or suggest a change](https://github.com/Yebot32/Retro-bug/issues/new/choose), or say hi on [Discord](https://discord.gg/hPefjfkkVs). Sending a patch? Start with the [contribution guide](CONTRIBUTING.md).

<details>
<summary><strong>Build from source</strong></summary>
<br>

- **Android:** Git Bash, JDK 17, Android SDK Platform 36, Build Tools 36.1.0, NDK 28.2.13676358 and CMake 3.31.6. Follow the [Windows build workflow](.github/workflows/build-apk.yml).
- **iPhone and iPad:** on macOS with Xcode, XcodeGen and CMake, run `tools/build_ios_ipa.sh` for an unsigned IPA. See the [Apple build workflow](.github/workflows/host-and-ios.yml).

</details>

---

<div align="center">

Made by **Yebot Studios**

[YouTube](https://www.youtube.com/@Yebot32) &nbsp;·&nbsp; [Support RetroBug](https://www.paypal.com/paypalme/Yebot32) &nbsp;·&nbsp; [Apache 2.0 license](LICENSE)

</div>
