# RetroBug 0.1.4

## Android

### New

- **Game controllers.** Sticks move an on-screen pointer and A touches, so holding it drags. L1/L2 and R1/R2 hold
  the left and right sides, the d-pad swipes and X taps the middle. If a game reads your controller itself, turn
  this off in the game's settings.
- KitKat and Oreo library themes.

### Fixed

- Newer phones no longer block some old games from installing, such as Fruit Ninja vs. Skittles and Time Surfer.
- Old games can again use plain http, and no longer close when they ask for the phone's ID.
- The original Angry Birds (7.5.0) no longer closes during startup.
- Time Surfer (1.8) no longer closes while opening its save database.
- Crashes found by launching the converted game library.
- Some compressed textures that did not draw.

### Updating

Back up your saves and install over your current app. Keep the original game APK, then hold each game and choose
**Settings → Rebuild copy** to get the fixes.

## iPhone and iPad (experimental)

### New

- The KitKat and Oreo library themes, with a picker in Settings.
- Game controllers drive touch-only games, with the same buttons as on Android (B and Start do nothing).
- Unity games keep their progress and settings after you close them. Before this version they were lost.
- Games made for portrait, such as Rolling Sky, now turn the screen upright.
- Where's My Mickey opens for the first time. It has been tested up to its age screen.

### Fixed

- Mad Truck Challenge no longer closes at random while it draws.
- OREO: Twist, Lick, Dunk and Turbo FAST no longer close while loading, but they still show a grey screen.
- Games on iPads with a lot of memory are told a size that a 32-bit game can handle.

### Known problems

- FC All-Stars and Epic need their OBB data file.
- Nutty Fluffies loads but stops at a blank menu.
- Games whose servers have closed cannot get past their download or sign-in screen.

### Updating

Install the new IPA with the same Apple account and bundle ID, over your current app.
